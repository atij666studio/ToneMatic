#include "RecordingOptions.h"
#include "EngineHelpers.h"
#include "PluginHosting.h"

namespace RecordingOptions
{
namespace
{
    const juce::Identifier recordSafeProp ("tonematicRecordSafe"),
                           lowLatencyOnProp ("tonematicLowLatencyOn"),
                           lowLatencyBypassedProp ("tonematicLowLatencyBypassed");   // the plugin IDs it bypassed

    // Plugins that delay the sound by more than this are bypassed in Low Latency Monitoring.
    constexpr double latencyLimitSeconds = 0.0005;

    te::WaveInputDevice* firstWaveInput (te::Engine& engine)
    {
        auto& dm = engine.getDeviceManager();
        return dm.getNumWaveInDevices() > 0 ? dm.getWaveInDevice (0) : nullptr;
    }

    template <typename Fn>
    void forEachWaveInput (te::Engine& engine, Fn&& fn)
    {
        auto& dm = engine.getDeviceManager();

        for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
            if (auto* d = dm.getWaveInDevice (i))
                fn (*d);
    }

    // The plugins Low Latency Monitoring looks at: the armed tracks' inserts and the master chain.
    juce::Array<te::Plugin*> candidates (te::Edit& edit)
    {
        juce::Array<te::Plugin*> list;

        for (auto* t : te::getAudioTracks (edit))
            if (AtijEngine::isTrackArmed (*t))
                list.addArray (PluginHosting::getInserts (*t));

        for (auto* p : edit.getMasterPluginList())
            if (p != edit.getMasterVolumePlugin().get())
                list.add (p);

        return list;
    }

    juce::StringArray bypassedIDs (te::Edit& edit)
    {
        auto ids = juce::StringArray::fromTokens (edit.state.getProperty (lowLatencyBypassedProp).toString(), ",", {});
        ids.removeEmptyStrings();
        return ids;
    }

    void setEnabledQuietly (te::Plugin& p, bool on)
    {
        // Not an undo step: Low Latency Monitoring is a listening mode, put back on its own.
        p.state.setProperty (te::IDs::enabled, on, nullptr);
    }
}

//==============================================================================
juce::StringArray getFormats (te::Engine& engine)
{
    if (auto* d = firstWaveInput (engine))
        return d->getRecordFormatNames();

    auto& afm = engine.getAudioFileFormatManager();
    return { afm.getWavFormat()->getFormatName(), afm.getAiffFormat()->getFormatName(), afm.getFlacFormat()->getFormatName() };
}

juce::String getFormat (te::Engine& engine)
{
    auto* d = firstWaveInput (engine);
    return d != nullptr ? d->getOutputFormat() : engine.getAudioFileFormatManager().getDefaultFormat()->getFormatName();
}

juce::Array<int> getBitDepths (te::Engine& engine)
{
    auto* d = firstWaveInput (engine);
    return d != nullptr ? d->getAvailableBitDepths() : juce::Array<int> { 16, 24, 32 };
}

int getBitDepth (te::Engine& engine)
{
    auto* d = firstWaveInput (engine);
    return d != nullptr ? d->getBitDepth() : 24;
}

void setFormat (te::Engine& engine, const juce::String& name)
{
    forEachWaveInput (engine, [&name] (te::WaveInputDevice& d) { d.setOutputFormat (name); });
}

void setBitDepth (te::Engine& engine, int bits)
{
    forEachWaveInput (engine, [bits] (te::WaveInputDevice& d)
    {
        if (d.getAvailableBitDepths().contains (bits))
            d.setBitDepth (bits);
    });
}

//==============================================================================
// (The click reads these two settings -- Tracktion's own sounds when they're empty.)
juce::String getClickFile (te::Engine& engine, bool accent)
{
    return engine.getPropertyStorage().getProperty (accent ? te::SettingID::clickTrackSampleBig : te::SettingID::clickTrackSampleSmall).toString();
}

void setClickFile (te::Engine& engine, bool accent, const juce::File& file)
{
    engine.getPropertyStorage().setProperty (accent ? te::SettingID::clickTrackSampleBig : te::SettingID::clickTrackSampleSmall,
                                             file == juce::File() ? juce::String() : file.getFullPathName());
    te::TransportControl::restartAllTransports (engine, false);
}

//==============================================================================
bool isRecordSafe (const te::Track& track)   { return (bool) track.state.getProperty (recordSafeProp, false); }

void setRecordSafe (te::Track& track, bool safe)
{
    track.edit.getUndoManager().beginNewTransaction (safe ? "Record Safe" : "Record Safe Off");
    track.state.setProperty (recordSafeProp, safe, &track.edit.getUndoManager());

    // Made safe while armed: disarmed.
    if (auto* audio = dynamic_cast<te::AudioTrack*> (&track); audio != nullptr && safe && AtijEngine::isTrackArmed (*audio))
        for (auto instance : track.edit.getAllInputDevices())
            if (te::isOnTargetTrack (*instance, *audio, 0))
                instance->setRecordingEnabled (audio->itemID, false);
}

void styleArmButton (juce::Button& b, const te::Track& track)
{
    const bool safe = isRecordSafe (track);
    const juce::String text = safe ? juce::String (juce::CharPointer_UTF8 ("RÌ¶")) : juce::String ("R");   // (R with a strike)

    if (b.getButtonText() != text)
    {
        b.setButtonText (text);
        b.setAlpha (safe ? 0.45f : 1.0f);
        b.setTooltip (safe ? "Record Safe: this track can't be armed (Ctrl+click to allow it again)"
                           : "Record arm (Ctrl+click: Record Safe, so it can't be armed by accident)");
    }
}

//==============================================================================
bool isLowLatency (te::Edit& edit)   { return (bool) edit.state.getProperty (lowLatencyOnProp, false); }

int refreshLowLatency (te::Edit& edit)
{
    if (! isLowLatency (edit))
        return 0;

    auto ids = bypassedIDs (edit);
    int n = 0;

    for (auto* p : candidates (edit))
    {
        if (p->isEnabled() && p->getLatencySeconds() > latencyLimitSeconds)
        {
            setEnabledQuietly (*p, false);
            ids.addIfNotAlreadyThere (p->itemID.toString());
            ++n;
        }
    }

    edit.state.setProperty (lowLatencyBypassedProp, ids.joinIntoString (","), nullptr);

    if (n > 0)
        edit.restartPlayback();   // (delay compensation follows)

    return n;
}

int setLowLatency (te::Edit& edit, bool on)
{
    if (on == isLowLatency (edit))
        return 0;

    if (on)
    {
        edit.state.setProperty (lowLatencyOnProp, true, nullptr);
        return refreshLowLatency (edit);
    }

    // Off: back on, just the ones it bypassed (and still bypassed).
    int n = 0;
    const auto ids = bypassedIDs (edit);

    for (auto* p : te::getAllPlugins (edit, true))
        if (ids.contains (p->itemID.toString()) && ! p->isEnabled())
        {
            setEnabledQuietly (*p, true);
            ++n;
        }

    edit.state.removeProperty (lowLatencyOnProp, nullptr);
    edit.state.removeProperty (lowLatencyBypassedProp, nullptr);
    edit.restartPlayback();
    return n;
}

//==============================================================================
double minutesLeft (te::Edit& edit)
{
    auto folder = edit.editFileRetriever ? edit.editFileRetriever().getParentDirectory()
                                         : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    const auto free = folder.getBytesFreeOnVolume();

    if (free <= 0)
        return -1.0;

    int armed = 0;

    for (auto* t : te::getAudioTracks (edit))
        armed += AtijEngine::isTrackArmed (*t) ? 1 : 0;

    const double rate = edit.engine.getDeviceManager().getSampleRate() > 0.0 ? edit.engine.getDeviceManager().getSampleRate() : 48000.0;
    const double bytesPerSecond = rate * 2.0 * (getBitDepth (edit.engine) / 8.0) * juce::jmax (1, armed);
    return (double) free / bytesPerSecond / 60.0;
}

static juce::String describeMinutes (double m)
{
    if (m < 0.0)
        return "unknown";

    const auto total = (juce::int64) m;
    return total >= 60 ? juce::String (total / 60) + " h " + juce::String (total % 60) + " min" : juce::String (total) + " min";
}

juce::PopupMenu createMenu (te::Edit& edit, std::function<void (const juce::String&)> status)
{
    auto& engine = edit.engine;
    juce::PopupMenu menu, formats, depths, clicks;

    for (auto& f : getFormats (engine))
        formats.addItem (f, true, f == getFormat (engine), [&engine, f, status]
        {
            setFormat (engine, f);
            if (status) status ("New recordings: " + f + ", " + juce::String (getBitDepth (engine)) + "-bit");
        });

    for (auto bits : getBitDepths (engine))
        depths.addItem (bits == 32 ? juce::String ("32-bit float") : juce::String (bits) + "-bit", true, bits == getBitDepth (engine), [&engine, bits, status]
        {
            setBitDepth (engine, bits);
            if (status) status ("New recordings: " + getFormat (engine) + ", " + juce::String (getBitDepth (engine)) + "-bit");
        });

    menu.addSubMenu ("Recording File Format", formats);
    menu.addSubMenu ("Bit Depth", depths);

    // The click's own sounds.
    auto chooseClick = [&engine] (bool accent)
    {
        static std::shared_ptr<juce::FileChooser> chooser;
        chooser = std::make_shared<juce::FileChooser> (accent ? "Click sound for the first beat of each bar" : "Click sound for the other beats",
                                                       juce::File(), engine.getAudioFileFormatManager().readFormatManager.getWildcardForAllFormats());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [&engine, accent] (const juce::FileChooser& fc)
        {
            if (fc.getResult().existsAsFile())
                setClickFile (engine, accent, fc.getResult());
        });
    };
    auto clickName = [&engine] (bool accent)
    {
        auto f = getClickFile (engine, accent);
        return f.isEmpty() ? juce::String ("ToneMatic's") : juce::File (f).getFileName();
    };

    clicks.addItem ("Accent (first beat): " + clickName (true) + "...", [chooseClick] { chooseClick (true); });
    clicks.addItem ("Other beats: " + clickName (false) + "...", [chooseClick] { chooseClick (false); });
    clicks.addSeparator();
    clicks.addItem ("ToneMatic's Own Sounds", getClickFile (engine, true).isNotEmpty() || getClickFile (engine, false).isNotEmpty(), false, [&engine]
    {
        setClickFile (engine, true, {});
        setClickFile (engine, false, {});
    });
    menu.addSubMenu ("Click Sounds", clicks);
    menu.addSeparator();

    menu.addItem ("Low Latency Monitoring (bypass plugins that delay the sound, on armed tracks and the master)", true, isLowLatency (edit),
                  [e = &edit, status]
    {
        const bool on = ! isLowLatency (*e);
        const int n = setLowLatency (*e, on);
        if (status) status (on ? "Low Latency Monitoring: " + juce::String (n) + " plugin" + (n == 1 ? "" : "s") + " bypassed"
                               : "Low Latency Monitoring off: " + juce::String (n) + " plugin" + (n == 1 ? "" : "s") + " back on");
    });

    menu.addSeparator();
    menu.addItem ("Recording time left: " + describeMinutes (minutesLeft (edit)) + "  (Ctrl+click a track's R for Record Safe)", false, false, [] {});
    return menu;
}

//==============================================================================
juce::String runTest (te::Edit& edit)
{
    juce::String report;
    auto line = [&report] (const juce::String& t) { report << t << juce::newLine; };
    auto& engine = edit.engine;

    // Format and bit depth (put back after).
    const auto oldFormat = getFormat (engine);
    const auto oldBits = getBitDepth (engine);
    line ("formats: " + getFormats (engine).joinIntoString (", ") + "; now " + oldFormat + " " + juce::String (oldBits) + "-bit; inputs "
          + juce::String (engine.getDeviceManager().getNumWaveInDevices()));

    if (engine.getDeviceManager().getNumWaveInDevices() > 0)
    {
        const auto flac = getFormats (engine)[2];
        setFormat (engine, flac);
        setBitDepth (engine, 16);
        line ("set " + flac + " 16-bit: now " + getFormat (engine) + " " + juce::String (getBitDepth (engine)) + "-bit");
        setFormat (engine, oldFormat);
        setBitDepth (engine, oldBits);
        line ("put back: " + getFormat (engine) + " " + juce::String (getBitDepth (engine)) + "-bit");
    }

    // Record Safe.
    auto tracks = te::getAudioTracks (edit);

    if (tracks.isEmpty())
        return report + "no track";

    auto& track = *tracks[0];
    setRecordSafe (track, true);
    AtijEngine::setTrackArmed (track, true);
    line ("Record Safe on: arming it leaves it " + juce::String (AtijEngine::isTrackArmed (track) ? "ARMED" : "not armed"));
    setRecordSafe (track, false);
    line ("Record Safe off: " + juce::String (isRecordSafe (track) ? "still safe" : "not safe"));

    // Low Latency Monitoring: a plugin with latency (a negative track delay reports some) on the master.
    auto plugin = edit.getPluginCache().createNewPlugin ("tonematicTrackAlign", {});
    edit.getMasterPluginList().insertPlugin (plugin, 0, nullptr);
    plugin->state.setProperty ("delayMs", -5.0f, nullptr);
    line ("a master plugin with " + juce::String (plugin->getLatencySeconds() * 1000.0, 1) + " ms latency, enabled: " + (plugin->isEnabled() ? "yes" : "no"));
    const int off = setLowLatency (edit, true);
    line ("Low Latency on: bypassed " + juce::String (off) + "; the plugin enabled: " + (plugin->isEnabled() ? "yes" : "no"));
    const int back = setLowLatency (edit, false);
    line ("off: " + juce::String (back) + " back on; the plugin enabled: " + (plugin->isEnabled() ? "yes" : "no"));
    line ("undo steps added by it: " + juce::String (edit.getUndoManager().canUndo() ? "(see the undo list)" : "none"));

    const auto m = minutesLeft (edit);
    line ("recording time left: " + describeMinutes (m) + (m > 0.0 ? " (a number)" : ""));
    return report;
}
}
