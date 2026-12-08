#pragma once

#include <cstddef>
#include <memory>

// Ableton Link (Ableton, GPLv2+; third_party/link) wrapped on its own: Link
// brings asio and winsock, which mustn't meet JUCE's Windows headers, so only
// LinkSession.cpp includes them. Everything here is thread-safe (the app
// thread side of Link's API).
class LinkSession
{
public:
    explicit LinkSession (double bpm);
    ~LinkSession();

    void enable (bool);
    bool isEnabled() const;
    std::size_t peers() const;

    double tempo() const;
    void setTempo (double bpm);

    // Start / stop shared with the other apps (when they share it too).
    void enableStartStopSync (bool);
    bool isPlaying() const;
    void setPlaying (bool);   // starting puts beat 0 now

    double beat (double quantum) const;
    double phase (double quantum) const;   // 0..quantum

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
