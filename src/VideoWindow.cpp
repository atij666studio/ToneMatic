#include "VideoWindow.h"
#include <thread>
#include "VideoDecoder.h"
#include "SessionFiles.h"
#include "EngineHelpers.h"
#include "pt/PTColours.h"

namespace
{
    // Decodes on its own thread: the window asks for a time, the thread
    // delivers the frame for it.
    class FrameThread : public juce::Thread
    {
    public:
        explicit FrameThread (juce::File f) : juce::Thread ("Video frames"), file (std::move (f))   { startThread(); }
        ~FrameThread() override   { stopThread (3000); }

        std::atomic<double> wanted { 0.0 };
        std::atomic<double> shownTime { -1.0 };
        std::atomic<bool> opened { false }, failed { false }, fresh { false };
        juce::String error;            // set before failed
        double duration = 0.0;         // set before opened
        int width = 0, height = 0;

        juce::Image takeFrame()
        {
            const juce::ScopedLock sl (lock);
            fresh = false;
            return latest;
        }

    private:
        juce::File file;
        juce::CriticalSection lock;
        juce::Image latest;

        void run() override
        {
            VideoDecoder decoder;
            juce::String err;

            if (! decoder.open (file, err))
            {
                error = err;
                failed = true;
                return;
            }

            duration = decoder.getDuration();
            width = decoder.getWidth();
            height = decoder.getHeight();
            opened = true;

            double done = -1.0;
            juce::Image frame;

            while (! threadShouldExit())
            {
                const double t = juce::jlimit (0.0, juce::jmax (0.0, duration - 0.001), wanted.load());

                if (std::abs (t - done) < 0.25 / decoder.getFrameRate())
                {
                    wait (5);
                    continue;
                }

                if (decoder.readFrameAt (t, frame))
                {
                    const juce::ScopedLock sl (lock);
                    latest = frame.createCopy();
                    shownTime = t;
                    fresh = true;
                }

                done = t;
            }
        }
    };

    class Window : public juce::DocumentWindow,
                   private juce::Timer
    {
    public:
        explicit Window (te::Edit& e)
            : juce::DocumentWindow ("Video", juce::Colours::black, juce::DocumentWindow::closeButton), edit (&e)
        {
            setContentOwned (new View (*this), false);
            setUsingNativeTitleBar (true);
            setResizable (true, true);
            setResizeLimits (240, 160, 3840, 2160);
            centreWithSize (640, 380);
            frames = std::make_unique<FrameThread> (VideoWindow::getVideoFile (e));
            setName ("Video -- " + VideoWindow::getVideoFile (e).getFileName());
            setVisible (true);
            startTimerHz (30);
        }

        ~Window() override   { frames.reset(); }

        void closeButtonPressed() override   { juce::MessageManager::callAsync ([] { VideoWindow::close(); }); }

        bool saveShownFrame (const juce::File& png)
        {
            if (! image.isValid())
                return false;

            png.deleteFile();
            juce::FileOutputStream out (png);
            return out.openedOk() && juce::PNGImageFormat().writeImageToStream (image.rescaled (image.getWidth() / 2, image.getHeight() / 2), out);
        }

        juce::String describeState()
        {
            if (frames == nullptr || frames->failed)
                return "no video open: " + (frames != nullptr ? frames->error : juce::String());

            if (! frames->opened)
                return "still opening";

            return "video open (" + juce::String (frames->width) + "x" + juce::String (frames->height) + ", "
                   + juce::String (frames->duration, 1) + " s), showing the frame for " + juce::String (frames->shownTime.load(), 2) + " s";
        }

    private:
        struct View : juce::Component
        {
            explicit View (Window& w) : owner (w)   { setSize (640, 360); }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (juce::Colours::black);
                auto r = getLocalBounds().toFloat();

                if (owner.image.isValid())
                {
                    // Letterboxed to the video's shape.
                    const float scale = juce::jmin (r.getWidth() / (float) owner.image.getWidth(), r.getHeight() / (float) owner.image.getHeight());
                    auto area = r.withSizeKeepingCentre ((float) owner.image.getWidth() * scale, (float) owner.image.getHeight() * scale);
                    g.drawImage (owner.image, area, juce::RectanglePlacement::stretchToFit);
                }
                else
                {
                    g.setColour (PT::textSecondary);
                    g.setFont (juce::FontOptions (14.0f));
                    g.drawFittedText (owner.message, getLocalBounds().reduced (20), juce::Justification::centred, 4);
                }

                // Where the picture is, in minutes:seconds.hundredths.
                const int total = juce::jmax (0, juce::roundToInt (owner.lastTime * 100.0));
                auto stamp = juce::String::formatted ("%02d:%02d.%02d", total / 6000, (total / 100) % 60, total % 100);
                auto box = r.removeFromBottom (24.0f).withSizeKeepingCentre (96.0f, 20.0f);
                g.setColour (juce::Colours::black.withAlpha (0.6f));
                g.fillRoundedRectangle (box, 4.0f);
                g.setColour (juce::Colours::white);
                g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
                g.drawText (stamp, box, juce::Justification::centred);
            }

            Window& owner;
        };

        te::Edit::WeakRef edit;
        std::unique_ptr<FrameThread> frames;
        juce::Image image;
        juce::String message { "Opening the video..." };
        double lastTime = 0.0;

        void timerCallback() override
        {
            auto* e = dynamic_cast<te::Edit*> (edit.get());

            if (e == nullptr)
                return closeButtonPressed();

            // The frame for the playhead -- playing, scrubbing or at any Varispeed speed alike.
            lastTime = e->getTransport().getPosition().inSeconds() - VideoWindow::getOffset (*e);
            frames->wanted = juce::jmax (0.0, lastTime);

            if (frames->failed && message.startsWith ("Opening"))
                message = "Couldn't open the video: " + frames->error;

            if (frames->fresh)
                image = frames->takeFrame();

            if (auto* view = getContentComponent())
                view->repaint();

            setAlwaysOnTop (juce::Process::isForegroundProcess());
        }
    };

    std::unique_ptr<Window>& current()
    {
        static std::unique_ptr<Window> w;
        return w;
    }

    std::unique_ptr<juce::FileChooser>& chooser()
    {
        static std::unique_ptr<juce::FileChooser> c;
        return c;
    }
}

void VideoWindow::show (te::Edit& edit)
{
    if (! getVideoFile (edit).existsAsFile())
        return chooseAndImport (edit);

    current() = std::make_unique<Window> (edit);
}

void VideoWindow::close()       { current().reset(); }
bool VideoWindow::isShowing()   { return current() != nullptr; }
bool VideoWindow::saveShownFrame (const juce::File& png)   { return current() != nullptr && current()->saveShownFrame (png); }
juce::String VideoWindow::describeState()   { return current() != nullptr ? current()->describeState() : juce::String ("no window"); }

void VideoWindow::chooseAndImport (te::Edit& edit)
{
    chooser() = std::make_unique<juce::FileChooser> ("Import Video", juce::File::getSpecialLocation (juce::File::userMoviesDirectory),
                                                     "*.mp4;*.mov;*.m4v;*.avi;*.wmv;*.mkv");
    te::Edit::WeakRef ref (&edit);

    chooser()->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [ref] (const juce::FileChooser& fc)
    {
        auto* e = dynamic_cast<te::Edit*> (ref.get());

        if (e == nullptr || ! fc.getResult().existsAsFile())
            return;

        e->state.setProperty (fileProp, fc.getResult().getFullPathName(), &e->getUndoManager());
        e->state.setProperty (offsetProp, 0.0, &e->getUndoManager());
        current() = std::make_unique<Window> (*e);
    });
}

juce::File VideoWindow::extractSoundtrack (te::Edit& edit, juce::String& error)
{
    auto video = getVideoFile (edit);
    auto sessionFile = edit.editFileRetriever ? edit.editFileRetriever() : juce::File();

    if (! video.existsAsFile())
    {
        error = "The session has no video (File > Import Video first).";
        return {};
    }

    if (sessionFile == juce::File())
    {
        error = "Save the session first -- the sound goes in its Audio folder.";
        return {};
    }

    auto folder = SessionFiles::getAudioFolder (sessionFile);
    folder.createDirectory();
    auto wav = folder.getNonexistentChildFile (juce::File::createLegalFileName (video.getFileNameWithoutExtension()) + " (audio)", ".wav", false);

    if (! VideoDecoder::extractAudio (video, wav, error))
    {
        wav.deleteFile();
        return {};
    }

    return wav;
}

void VideoWindow::importSoundtrack (te::Edit& edit, std::function<void (juce::String)> done)
{
    te::Edit::WeakRef ref (&edit);

    std::thread ([ref, done]
    {
        juce::String error;
        juce::File wav;

        if (auto* e = dynamic_cast<te::Edit*> (ref.get()))
            wav = extractSoundtrack (*e, error);

        juce::MessageManager::callAsync ([ref, done, wav, error]
        {
            auto* e = dynamic_cast<te::Edit*> (ref.get());

            if (e == nullptr)
                return;

            if (error.isNotEmpty() || ! wav.existsAsFile())
            {
                if (done) done (error.isNotEmpty() ? error : juce::String ("Nothing was extracted."));
                return;
            }

            auto* track = AtijEngine::getOrAddAudioTrack (*e, (int) te::getAudioTracks (*e).size());
            track->setName (getVideoFile (*e).getFileNameWithoutExtension() + " (audio)");
            auto result = SessionFiles::importAudio (*track, wav, getOffset (*e));

            if (done) done (result);
        });
    }).detach();
}

void VideoWindow::remove (te::Edit& edit)
{
    close();
    edit.state.removeProperty (fileProp, &edit.getUndoManager());
    edit.state.removeProperty (offsetProp, &edit.getUndoManager());
}
