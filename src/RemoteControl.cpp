#include "RemoteControl.h"
#include "EngineHelpers.h"
#include "MarkersWindow.h"

namespace RemoteControl
{
namespace
{
    // The page the phone opens: dark, big touch targets, polling /state.
    const char* const page = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1, maximum-scale=1">
<title>ToneMatic Remote</title>
<style>
:root { color-scheme: dark; }
body { margin:0; font-family: -apple-system, Segoe UI, Roboto, sans-serif; background:#1b1c1f; color:#e6e6e3; }
header { padding:12px 16px 4px; display:flex; justify-content:space-between; align-items:baseline; }
h1 { font-size:15px; margin:0; letter-spacing:.08em; text-transform:uppercase; color:#ffb02e; }
#session { font-size:13px; color:#9a9da3; }
#counter { margin:6px 16px; background:#0b0c0d; border-radius:6px; padding:10px 14px; font: 600 34px ui-monospace, Consolas, monospace; color:#4bea6a; text-align:right; }
#sub { margin:0 16px 8px; font-size:12px; color:#8a8d92; text-align:right; }
.row { display:flex; gap:8px; padding:0 16px 10px; }
button { flex:1; min-width:0; min-height:56px; border:0; border-radius:8px; background:#33363b; color:#e6e6e3; font-size:15px; font-weight:600; }
button:active { background:#4a4e55; }
button.on { background:#2d5d3a; color:#bff5c9; }
button.rec { color:#ff5a4a; }
button.rec.on { background:#7a1d18; color:#ffd2c8; }
.big { font-size:24px; }
h2 { font-size:12px; letter-spacing:.12em; color:#8a8d92; margin:14px 16px 6px; text-transform:uppercase; }
.track { margin:0 16px 8px; background:#26282c; border-radius:8px; padding:10px 12px; }
.track .name { font-weight:600; margin-bottom:8px; display:flex; justify-content:space-between; }
.track .db { color:#8a8d92; font-weight:400; font-variant-numeric: tabular-nums; }
.track .btns { display:flex; gap:6px; margin-bottom:8px; }
.track .btns button { min-height:40px; font-size:13px; }
.track button.mute.on { background:#8a6a12; color:#fff3c8; }
.track button.solo.on { background:#2a5f8a; color:#d2ecff; }
.track button.arm.on { background:#7a1d18; color:#ffd2c8; }
input[type=range] { width:100%; height:32px; }
.markers { display:flex; flex-wrap:wrap; gap:8px; padding:0 16px 24px; }
.markers button { flex:0 0 auto; min-height:44px; padding:0 14px; font-size:13px; }
#status { position:fixed; bottom:0; left:0; right:0; padding:6px 16px; font-size:12px; background:#7a1d18; display:none; }
</style></head><body>
<header><h1>ToneMatic</h1><span id="session"></span></header>
<div id="counter">-</div><div id="sub"></div>
<div class="row"><button class="big" onclick="cmd('do=start')">&#x23EE;</button><button class="big" id="stop" onclick="cmd('do=stop')">&#x25A0;</button>
<button class="big" id="play" onclick="cmd('do=play')">&#x25B6;</button><button class="big rec" id="rec" onclick="cmd('do=record')">&#x25CF;</button></div>
<div class="row"><button id="loop" onclick="cmd('do=loop')">Loop</button><button id="click" onclick="cmd('do=click')">Click</button>
<button onclick="cmd('do=undo')">Undo</button><button onclick="cmd('do=save')">Save</button></div>
<h2>Markers</h2><div class="markers" id="markers"></div>
<h2>Tracks</h2><div id="tracks"></div>
<div id="status">Not connected -- is ToneMatic's remote still on?</div>
<script>
let dragging = -1, built = "";
function cmd(q) { fetch('/cmd?' + q).catch(() => {}); setTimeout(poll, 80); }
function esc(s) { return s.replace(/[&<>"]/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c])); }
function poll() {
  fetch('/state').then(r => r.json()).then(s => {
    document.getElementById('status').style.display = 'none';
    document.getElementById('session').textContent = s.session;
    document.getElementById('counter').textContent = s.bars;
    document.getElementById('sub').textContent = s.time + '   ' + s.tempo + ' BPM';
    document.getElementById('play').className = 'big' + (s.playing && !s.recording ? ' on' : '');
    document.getElementById('rec').className = 'big rec' + (s.recording ? ' on' : '');
    document.getElementById('loop').className = s.looping ? 'on' : '';
    document.getElementById('click').className = s.click ? 'on' : '';
    const shape = s.tracks.map(t => t.name).join('|') + '#' + s.markers.join('|');
    if (shape !== built) {
      built = shape;
      document.getElementById('markers').innerHTML = s.markers.map((m, i) => '<button onclick="cmd(\'do=marker&i=' + i + '\')">' + esc(m) + '</button>').join('') || '<span style="color:#666;font-size:13px">(none)</span>';
      document.getElementById('tracks').innerHTML = s.tracks.map((t, i) =>
        '<div class="track"><div class="name"><span>' + esc(t.name) + '</span><span class="db" id="db' + i + '"></span></div>' +
        '<div class="btns"><button class="mute" id="m' + i + '" onclick="cmd(\'t=' + i + '&mute=1\')">Mute</button>' +
        '<button class="solo" id="s' + i + '" onclick="cmd(\'t=' + i + '&solo=1\')">Solo</button>' +
        '<button class="arm" id="a' + i + '" onclick="cmd(\'t=' + i + '&arm=1\')">Rec</button></div>' +
        '<input type="range" min="-60" max="6" step="0.5" id="v' + i + '" ' +
        'ontouchstart="dragging=' + i + '" onmousedown="dragging=' + i + '" ontouchend="dragging=-1" onmouseup="dragging=-1" ' +
        'oninput="fetch(\'/cmd?t=' + i + '&vol=\' + this.value)"></div>').join('');
    }
    s.tracks.forEach((t, i) => {
      document.getElementById('m' + i).className = 'mute' + (t.mute ? ' on' : '');
      document.getElementById('s' + i).className = 'solo' + (t.solo ? ' on' : '');
      document.getElementById('a' + i).className = 'arm' + (t.arm ? ' on' : '');
      document.getElementById('db' + i).textContent = (t.vol > 0 ? '+' : '') + t.vol.toFixed(1) + ' dB';
      if (dragging !== i) document.getElementById('v' + i).value = t.vol;
    });
  }).catch(() => { document.getElementById('status').style.display = 'block'; });
}
setInterval(poll, 300); poll();
</script></body></html>)HTML";

    juce::String jsonString (const juce::String& s)   { return juce::JSON::toString (juce::var (s)); }
}

//==============================================================================
Server::Server (std::function<te::Edit*()> e, std::function<void (const juce::String&)> a)
    : Thread ("ToneMatic Remote"), getEdit (std::move (e)), runAction (std::move (a))
{
}

Server::~Server()
{
    *alive = false;
    stop();
}

juce::String Server::start (int p, bool loopbackOnly)
{
    stop();
    port = p;
    loopback = loopbackOnly;
    listener = std::make_unique<juce::StreamingSocket>();

    if (! listener->createListener (port, loopbackOnly ? "127.0.0.1" : juce::String()))
    {
        listener.reset();
        return "Couldn't listen on port " + juce::String (port) + " (is something else using it?)";
    }

    timerCallback();
    startTimerHz (5);
    startThread();
    return {};
}

void Server::stop()
{
    stopTimer();

    if (listener != nullptr)
    {
        signalThreadShouldExit();
        listener->close();   // (unblocks waitForNextConnection)
        stopThread (2000);
        listener.reset();
    }
}

juce::String Server::getAddress() const
{
    if (loopback)
        return "http://127.0.0.1:" + juce::String (port);

    // This computer's address on the home network (Wi-Fi or cable).
    juce::String best;

    for (auto& a : juce::IPAddress::getAllAddresses (false))
    {
        const auto s = a.toString();

        if (s.startsWith ("127.") || s.startsWith ("169.254."))
            continue;

        if (best.isEmpty() || s.startsWith ("192.168.") || (s.startsWith ("10.") && ! best.startsWith ("192.168.")))
            best = s;
    }

    return "http://" + (best.isNotEmpty() ? best : juce::String ("localhost")) + ":" + juce::String (port);
}

void Server::run()
{
    while (! threadShouldExit())
    {
        std::unique_ptr<juce::StreamingSocket> client (listener != nullptr ? listener->waitForNextConnection() : nullptr);

        if (client == nullptr)
        {
            if (threadShouldExit())
                break;

            wait (20);
            continue;
        }

        serve (*client);
    }
}

void Server::serve (juce::StreamingSocket& client)
{
    // The request line is all it needs: "GET /cmd?t=2&mute=1 HTTP/1.1".
    juce::MemoryBlock data;
    char buffer[2048];

    for (int tries = 0; tries < 50 && data.getSize() < 16384; ++tries)
    {
        if (client.waitUntilReady (true, 100) <= 0)
            continue;

        const int n = client.read (buffer, sizeof (buffer), false);

        if (n <= 0)
            break;

        data.append (buffer, (size_t) n);

        if (data.toString().contains ("\r\n\r\n"))
            break;
    }

    const auto request = data.toString().upToFirstOccurrenceOf ("\r\n", false, false);
    const auto path = request.fromFirstOccurrenceOf (" ", false, false).upToFirstOccurrenceOf (" ", false, false);
    juce::String type;
    const auto body = handle (path, type);
    const auto bytes = body.toUTF8();
    const auto length = (int) std::strlen (bytes);

    juce::String header;
    header << "HTTP/1.1 200 OK\r\nContent-Type: " << type << "\r\nContent-Length: " << length
           << "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n";
    client.write (header.toRawUTF8(), (int) header.getNumBytesAsUTF8());
    client.write (bytes, length);
}

juce::String Server::handle (const juce::String& pathAndQuery, juce::String& contentType)
{
    const auto path = pathAndQuery.upToFirstOccurrenceOf ("?", false, false);

    if (path == "/state")
    {
        contentType = "application/json; charset=utf-8";
        const juce::ScopedLock sl (lock);
        return snapshot;
    }

    if (path == "/cmd")
    {
        juce::StringPairArray query;

        for (auto& pair : juce::StringArray::fromTokens (pathAndQuery.fromFirstOccurrenceOf ("?", false, false), "&", {}))
            query.set (juce::URL::removeEscapeChars (pair.upToFirstOccurrenceOf ("=", false, false)),
                       juce::URL::removeEscapeChars (pair.fromFirstOccurrenceOf ("=", false, false)));

        if (juce::MessageManager::getInstance()->isThisTheMessageThread())
            command (query);
        else
            juce::MessageManager::callAsync ([this, query, a = alive] { if (*a) command (query); });

        contentType = "text/plain";
        return "ok";
    }

    contentType = "text/html; charset=utf-8";
    return page;
}

void Server::command (const juce::StringPairArray& q)
{
    auto* edit = getEdit ? getEdit() : nullptr;

    if (edit == nullptr)
        return;

    auto& transport = edit->getTransport();
    const auto what = q["do"];

    if (what == "play")         { if (! transport.isPlaying()) transport.play (false); }
    else if (what == "stop")    { transport.stop (false, false); }
    else if (what == "record")  { AtijEngine::toggleRecording (*edit); }
    else if (what == "start")   { transport.setPosition (te::TimePosition()); }
    else if (what == "loop")    { transport.looping = ! transport.looping.get(); }
    else if (what == "click")   { edit->clickTrackEnabled = ! edit->clickTrackEnabled.get(); }
    else if (what == "undo")    { if (runAction) runAction ("undo"); }
    else if (what == "save")    { if (runAction) runAction ("save"); }
    else if (what == "marker")
    {
        auto markers = MarkersWindow::getSortedMarkers (*edit);

        if (auto* m = markers[q["i"].getIntValue()])
            transport.setPosition (m->getPosition().getStart());
    }

    if (q.containsKey ("t"))
    {
        auto tracks = te::getAudioTracks (*edit);

        if (auto* t = tracks[q["t"].getIntValue()])
        {
            if (q.containsKey ("mute"))  AtijEngine::toggleMute (*t);
            if (q.containsKey ("solo"))  AtijEngine::soloButtonClicked (*t);
            if (q.containsKey ("arm"))   AtijEngine::setTrackArmed (*t, ! AtijEngine::isTrackArmed (*t));

            if (q.containsKey ("vol"))
                if (auto vp = t->getVolumePlugin())
                    vp->setVolumeDb (juce::jlimit (-100.0f, 6.0f, q["vol"].getFloatValue()));
        }
    }

    timerCallback();   // (the page sees it at once)
}

void Server::timerCallback()
{
    auto* edit = getEdit ? getEdit() : nullptr;
    juce::String json ("{}");

    if (edit != nullptr)
    {
        auto& transport = edit->getTransport();
        auto& ts = edit->tempoSequence;
        const auto pos = transport.getPosition();
        const auto bb = ts.toBarsAndBeats (pos);
        const double seconds = pos.inSeconds();

        juce::String bars;
        bars << (bb.bars + 1) << "|" << (bb.getWholeBeats() + 1) << "|"
             << juce::String (juce::roundToInt (bb.getFractionalBeats().inBeats() * 1000.0)).paddedLeft ('0', 3);

        juce::String time;
        time << (int) (seconds / 60.0) << ":" << juce::String (std::fmod (seconds, 60.0), 3).paddedLeft ('0', 6);

        const auto name = edit->getName().isNotEmpty() || ! edit->editFileRetriever ? edit->getName()
                                                                                   : edit->editFileRetriever().getFileNameWithoutExtension();
        json = "{\"session\":" + jsonString (name) + ",\"playing\":" + (transport.isPlaying() ? "true" : "false")
             + ",\"recording\":" + (transport.isRecording() ? "true" : "false") + ",\"looping\":" + (transport.looping.get() ? "true" : "false")
             + ",\"click\":" + (edit->clickTrackEnabled.get() ? "true" : "false") + ",\"bars\":" + jsonString (bars)
             + ",\"time\":" + jsonString (time) + ",\"tempo\":" + juce::String (ts.getTempoAt (pos).getBpm(), 2) + ",\"tracks\":[";

        juce::StringArray tracks;

        for (auto* t : te::getAudioTracks (*edit))
        {
            const float vol = t->getVolumePlugin() != nullptr ? t->getVolumePlugin()->getVolumeDb() : 0.0f;
            tracks.add ("{\"name\":" + jsonString (t->getName()) + ",\"vol\":" + juce::String (juce::jmax (-60.0f, vol), 2)
                        + ",\"mute\":" + (t->isMuted (false) ? "true" : "false") + ",\"solo\":" + (t->isSolo (false) ? "true" : "false")
                        + ",\"arm\":" + (AtijEngine::isTrackArmed (*t) ? "true" : "false") + "}");
        }

        json << tracks.joinIntoString (",") << "],\"markers\":[";
        juce::StringArray markers;

        for (auto* m : MarkersWindow::getSortedMarkers (*edit))
            markers.add (jsonString (m->getName().isNotEmpty() ? m->getName() : juce::String ("Marker")));

        json << markers.joinIntoString (",") << "]}";
    }

    const juce::ScopedLock sl (lock);
    snapshot = json;
}

//==============================================================================
void showDialog (Server& server)
{
    const bool on = server.isRunning();
    juce::String text = on ? "On. On your phone or tablet (on the same Wi-Fi as this computer), open:\n\n    " + server.getAddress()
                             + "\n\nin its web browser -- transport, counter, every track's mute / solo / record / volume, and the markers.\n"
                               "(Add it to the home screen to open it like an app.)"
                           : juce::String ("Control ToneMatic from a phone or tablet on the same Wi-Fi: its web browser opens a remote with "
                                           "the transport, counter, every track's mute / solo / record / volume and the markers -- nothing "
                                           "to install.\n\nWindows may ask whether ToneMatic can use the network: allow it on private networks.");

    auto* w = new juce::AlertWindow ("Phone / Tablet Remote", text, juce::MessageBoxIconType::NoIcon);
    w->addButton (on ? "Switch Off" : "Switch On", 1);

    if (on)
        w->addButton ("Copy Address", 2);

    w->addButton ("Close", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([&server, on] (int result)
    {
        if (result == 2)
        {
            juce::SystemClipboard::copyTextToClipboard (server.getAddress());
            return;
        }

        if (result != 1)
            return;

        if (on)
        {
            server.stop();
            return;
        }

        if (auto error = server.start (8090); error.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Phone / Tablet Remote", error);
        else
            showDialog (server);   // (now with the address)
    }), true);
}
}
