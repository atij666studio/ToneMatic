#include "UpdateCheck.h"

namespace UpdateCheck
{
namespace
{
    // Results arrive on the message thread later: dropped once the app is closing.
    std::atomic<bool> closing { false };
    std::atomic<bool> checking { false };

    juce::String currentVersion()
    {
        auto* app = juce::JUCEApplicationBase::getInstance();
        return app != nullptr ? app->getApplicationVersion() : juce::String ("0.0.0");
    }

    juce::String fetch (const juce::String& address)
    {
        const juce::URL url (address);

        if (url.isLocalFile())
            return url.getLocalFile().loadFileAsString();

        if (auto stream = url.createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                   .withConnectionTimeoutMs (8000)
                                                   .withExtraHeaders ("Accept: application/vnd.github+json\r\nUser-Agent: ToneMatic")
                                                   .withNumRedirectsToFollow (5)))
            return stream->readEntireStreamAsString();

        return {};
    }

    void tell (const juce::String& message)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, TRANS ("Check for Updates"), message);
    }

    void offer (juce::PropertiesFile& settings, const Release& release)
    {
        juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::InfoIcon, "ToneMatic " + release.version + " is available",
                                               "You have " + currentVersion() + "."
                                                 + (release.notes.isNotEmpty() ? "\n\n" + release.notes : juce::String())
                                                 + "\n\nDownload it now? (Your sessions and settings stay as they are.)",
                                               TRANS ("Download"), TRANS ("Later"), TRANS ("Skip This Version"), nullptr,
                                               juce::ModalCallbackFunction::create ([&settings, release] (int result)
                                               {
                                                   if (result == 1 && release.download.isNotEmpty())
                                                       juce::URL (release.download).launchInDefaultBrowser();
                                                   else if (result == 0 && ! closing)
                                                       settings.setValue ("updateSkipVersion", release.version);
                                               }));
    }
}

std::optional<Release> parse (const juce::String& releaseJson)
{
    const auto json = juce::JSON::parse (releaseJson);
    Release r;
    r.version = json["tag_name"].toString().trim().trimCharactersAtStart ("vV");
    r.download = json["html_url"].toString();
    r.notes = json["body"].toString().trim();

    if (r.notes.length() > 600)
        r.notes = r.notes.substring (0, 600).upToLastOccurrenceOf (" ", false, false) + "...";

    if (auto* assets = json["assets"].getArray())
        for (auto& asset : *assets)
           #if JUCE_MAC
            if (asset["name"].toString().containsIgnoreCase ("macOS"))
           #elif JUCE_LINUX
            if (asset["name"].toString().containsIgnoreCase ("Linux"))
           #else
            if (asset["name"].toString().endsWithIgnoreCase (".exe"))
           #endif
                r.download = asset["browser_download_url"].toString();

    if (r.version.isEmpty() || ! r.version.containsOnly ("0123456789."))
        return std::nullopt;

    return r;
}

bool isNewer (const juce::String& candidate, const juce::String& current)
{
    auto a = juce::StringArray::fromTokens (candidate, ".", {});
    auto b = juce::StringArray::fromTokens (current, ".", {});

    for (int i = 0; i < juce::jmax (a.size(), b.size()); ++i)
    {
        const int x = a[i].getIntValue(), y = b[i].getIntValue();

        if (x != y)
            return x > y;
    }

    return false;
}

juce::String getUrl (juce::PropertiesFile& settings)
{
    return settings.getValue ("updateUrl", defaultUrl).trim();
}

bool isAutomatic (juce::PropertiesFile& settings)              { return settings.getBoolValue ("updateCheckAutomatic", true); }
void setAutomatic (juce::PropertiesFile& settings, bool on)   { settings.setValue ("updateCheckAutomatic", on); }

void check (juce::PropertiesFile& settings, bool userAsked)
{
    const auto address = getUrl (settings);

    if (address.isEmpty())
    {
        if (userAsked)
            tell ("This build of ToneMatic has no update address, so it can't look for new versions.");

        return;
    }

    if (checking.exchange (true))
        return;   // (one at a time)

    closing = false;

    juce::Thread::launch ([&settings, address, userAsked]
    {
        const auto release = parse (fetch (address));

        juce::MessageManager::callAsync ([&settings, release, userAsked]
        {
            checking = false;

            if (closing)
                return;

            settings.setValue ("updateLastCheck", juce::Time::getCurrentTime().toMilliseconds());

            if (! release)
            {
                if (userAsked)
                    tell ("Couldn't reach the update address. Check the internet connection and try again.");
            }
            else if (! isNewer (release->version, currentVersion()))
            {
                if (userAsked)
                    tell (TRANS ("You have the latest version") + " (" + currentVersion() + ").");
            }
            else if (userAsked || settings.getValue ("updateSkipVersion") != release->version)
            {
                offer (settings, *release);
            }
        });
    });
}

void atStartup (juce::PropertiesFile& settings)
{
    const auto last = juce::Time ((juce::int64) settings.getValue ("updateLastCheck", "0").getLargeIntValue());

    if (isAutomatic (settings) && getUrl (settings).isNotEmpty() && juce::Time::getCurrentTime() - last > juce::RelativeTime::days (1))
        check (settings, false);
}

void shutdown()
{
    closing = true;
}

juce::String test (const juce::File& folder, bool& ok)
{
    juce::String report;
    ok = true;

    const std::tuple<const char*, const char*, bool> comparisons[] =
    {
        { "0.2.0", "0.1.0", true }, { "0.10.0", "0.9.3", true }, { "1.0", "0.99.99", true }, { "0.1.0", "0.1.0", false },
        { "0.1", "0.1.0", false }, { "0.1.1", "0.1", true }, { "0.0.9", "0.1.0", false },
    };

    for (auto& [a, b, expected] : comparisons)
    {
        const bool newer = isNewer (a, b);
        report << a << (newer ? " newer than " : " not newer than ") << b << (newer == expected ? "" : "  WRONG") << "\n";
        ok = ok && newer == expected;
    }

    // A release as GitHub's API gives it (the parts read): the installer beside a manual.
    const auto file = folder.getChildFile ("latest-release.json");
    file.replaceWithText (R"({ "tag_name": "v9.8.7", "html_url": "https://github.com/x/Tonematic/releases/tag/v9.8.7",
                              "body": "Line one.\nLine two.",
                              "assets": [ { "name": "Tonematic-v9.8.7-User-Guide.pdf", "browser_download_url": "https://github.com/x/guide.pdf" },
                                          { "name": "Tonematic-v9.8.7-Windows-x64-Setup.exe", "browser_download_url": "https://github.com/x/setup.exe" } ] })");
    const auto fetched = parse (fetch (juce::URL (file).toString (false)));
    const bool fetchedOk = fetched && fetched->version == "9.8.7" && fetched->download == "https://github.com/x/setup.exe"
                           && fetched->notes == "Line one.\nLine two." && isNewer (fetched->version, currentVersion());
    report << "release fetched from " << juce::URL (file).toString (false) << ": " << (fetchedOk ? "ok" : "WRONG")
           << " (version " << (fetched ? fetched->version : juce::String ("none")) << ", this is " << currentVersion() << ")\n";
    ok = ok && fetchedOk;

    const auto noInstaller = parse (R"({ "tag_name": "1.0", "html_url": "https://github.com/x/releases/tag/1.0" })");
    const bool pageInstead = noInstaller && noInstaller->download.endsWith ("/tag/1.0");
    report << "a release without an installer: " << (pageInstead ? "its page offered" : "WRONG") << "\n";

    const bool rejects = ! parse ("<html>not found</html>") && ! parse (R"({ "message": "Not Found" })") && ! parse (R"({ "tag_name": "latest" })");
    report << "a page that isn't a release: " << (rejects ? "ignored" : "TAKEN") << "\n";
    ok = ok && pageInstead && rejects;
    return report;
}
}
