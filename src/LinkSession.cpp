#include "LinkSession.h"

#include <ableton/Link.hpp>

struct LinkSession::Impl
{
    explicit Impl (double bpm) : link (bpm) {}
    ableton::Link link;
};

LinkSession::LinkSession (double bpm) : impl (std::make_unique<Impl> (bpm)) {}
LinkSession::~LinkSession()   { impl->link.enable (false); }

void LinkSession::enable (bool on)              { impl->link.enable (on); }
bool LinkSession::isEnabled() const             { return impl->link.isEnabled(); }
std::size_t LinkSession::peers() const          { return impl->link.numPeers(); }
void LinkSession::enableStartStopSync (bool on) { impl->link.enableStartStopSync (on); }

double LinkSession::tempo() const
{
    return impl->link.captureAppSessionState().tempo();
}

void LinkSession::setTempo (double bpm)
{
    auto state = impl->link.captureAppSessionState();
    state.setTempo (bpm, impl->link.clock().micros());
    impl->link.commitAppSessionState (state);
}

bool LinkSession::isPlaying() const
{
    return impl->link.captureAppSessionState().isPlaying();
}

void LinkSession::setPlaying (bool playing)
{
    auto state = impl->link.captureAppSessionState();
    const auto now = impl->link.clock().micros();

    if (playing)
        state.setIsPlayingAndRequestBeatAtTime (true, now, 0.0, 4.0);
    else
        state.setIsPlaying (false, now);

    impl->link.commitAppSessionState (state);
}

double LinkSession::beat (double quantum) const
{
    return impl->link.captureAppSessionState().beatAtTime (impl->link.clock().micros(), quantum);
}

double LinkSession::phase (double quantum) const
{
    return impl->link.captureAppSessionState().phaseAtTime (impl->link.clock().micros(), quantum);
}
