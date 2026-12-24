#include "Server.h"
#include "BinaryData.h"
#include <random>

#if JUCE_WINDOWS
 #include <winsock2.h>
 #include <ws2tcpip.h>
#else
 #include <netinet/in.h>
 #include <netinet/tcp.h>
 #include <sys/socket.h>
#endif

namespace
{
    // SHA-1: lo exige el saludo de WebSocket (no se usa para seguridad).
    void sha1 (const juce::String& text, unsigned char out[20])
    {
        std::vector<unsigned char> d (text.toRawUTF8(), text.toRawUTF8() + text.getNumBytesAsUTF8());
        const juce::uint64 bits = (juce::uint64) d.size() * 8;
        d.push_back (0x80);
        while (d.size() % 64 != 56) d.push_back (0);
        for (int i = 7; i >= 0; --i) d.push_back ((unsigned char) (bits >> (i * 8)));
        juce::uint32 h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
        auto rol = [] (juce::uint32 v, int s) { return (v << s) | (v >> (32 - s)); };
        for (size_t p = 0; p < d.size(); p += 64)
        {
            juce::uint32 w[80];
            for (size_t i = 0; i < 16; ++i)
                w[i] = (juce::uint32) d[p + i * 4] << 24 | (juce::uint32) d[p + i * 4 + 1] << 16 | (juce::uint32) d[p + i * 4 + 2] << 8 | d[p + i * 4 + 3];
            for (int i = 16; i < 80; ++i) w[i] = rol (w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
            juce::uint32 a = h[0], b = h[1], c = h[2], e = h[4], dd = h[3];
            for (int i = 0; i < 80; ++i)
            {
                juce::uint32 f, k;
                if (i < 20)      { f = (b & c) | (~b & dd);            k = 0x5A827999; }
                else if (i < 40) { f = b ^ c ^ dd;                     k = 0x6ED9EBA1; }
                else if (i < 60) { f = (b & c) | (b & dd) | (c & dd);  k = 0x8F1BBCDC; }
                else             { f = b ^ c ^ dd;                     k = 0xCA62C1D6; }
                const auto t = rol (a, 5) + f + e + k + w[i];
                e = dd; dd = c; c = rol (b, 30); b = a; a = t;
            }
            h[0] += a; h[1] += b; h[2] += c; h[3] += dd; h[4] += e;
        }
        for (int i = 0; i < 20; ++i) out[i] = (unsigned char) (h[i / 4] >> (24 - (i % 4) * 8));
    }

    void tuneSocket (int fd)
    {
        int one = 1;
        setsockopt (fd, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*> (&one), sizeof (one));
       #if JUCE_MAC || JUCE_IOS
        setsockopt (fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof (one));
       #endif
    }

    int rawSend (int fd, const char* d, int n)
    {
       #if JUCE_LINUX
        return (int) ::send (fd, d, (size_t) n, MSG_NOSIGNAL);
       #elif JUCE_WINDOWS
        return ::send ((SOCKET) fd, d, n, 0);
       #else
        return (int) ::send (fd, d, (size_t) n, 0);
       #endif
    }

    juce::StringArray localAddresses()
    {
        juce::StringArray home, office, other;
        for (auto& ip : juce::IPAddress::getAllAddresses (false))
        {
            const auto s = ip.toString();
            if (s.startsWith ("127.") || s.startsWith ("169.254.") || s == "0.0.0.0") continue;
            if (s.startsWith ("192.168."))  home.addIfNotAlreadyThere (s);
            else if (s.startsWith ("10."))  office.addIfNotAlreadyThere (s);
            else                            other.addIfNotAlreadyThere (s);
        }
        home.addArray (office); home.addArray (other);
        return home;
    }
}

PocketServer::PocketServer (PocketRefProcessor& p) : Thread ("PocketRef server"), proc (p), pumpBuf (4096 * 2)
{
    static const char alphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";
    std::random_device rd;
    for (int i = 0; i < 12; ++i) key << juce::String::charToString ((juce::juce_wchar) alphabet[rd() % (sizeof (alphabet) - 1)]);

    for (int i = 0; i < 40 && port == 0; ++i)
        if (listener.createListener (17600 + i)) port = 17600 + i;

    if (port != 0) { startThread(); pumpThread.startThread (juce::Thread::Priority::high); }
}

PocketServer::~PocketServer()
{
    pumpThread.stopThread (2000);
    signalThreadShouldExit();
    listener.close();
    stopThread (3000);
    const juce::ScopedLock sl (clientsLock);
    clients.clear();
}

juce::String PocketServer::getUrl() const
{
    const auto a = localAddresses();
    if (port == 0 || a.isEmpty()) return {};
    return "http://" + a[addressIndex.load() % a.size()] + ":" + juce::String (port) + "/?k=" + key;
}

void PocketServer::nextAddress() { ++addressIndex; }

void PocketServer::run()
{
    while (! threadShouldExit())
    {
        if (listener.waitUntilReady (true, 200) == 1)
            if (auto* s = listener.waitForNextConnection())
            {
                tuneSocket (s->getRawSocketHandle());
                auto c = std::make_unique<Client> (*this, s);
                const juce::ScopedLock sl (clientsLock);
                if (clients.size() < 24) { c->startThread(); clients.add (c.release()); }
            }

        const juce::ScopedLock sl (clientsLock);
        for (int i = clients.size(); --i >= 0;)
            if (! clients[i]->isThreadRunning()) clients.remove (i);
    }
}

void PocketServer::pump()
{
    if (paused) return;
    for (;;)
    {
        bool onRef = false;
        const int n = proc.pullStream (pumpBuf.data(), 1024, onRef);
        if (n == 0) return;

        // Cabecera de 16 bytes + float32 intercalado, sin compresión.
        auto pk = std::make_shared<std::vector<char>> (16 + (size_t) n * 8);
        const juce::uint32 head[4] = { 0x31465250u, (juce::uint32) proc.streamRate.load(), (juce::uint32) n | (onRef ? 0x80000000u : 0u), seq++ };
        std::memcpy (pk->data(), head, 16);
        std::memcpy (pk->data() + 16, pumpBuf.data(), (size_t) n * 8);

        const juce::ScopedLock sl (clientsLock);
        for (auto* c : clients) if (c->live) c->push (pk);
    }
}

void PocketServer::Client::push (const Packet& p)
{
    const std::lock_guard<std::mutex> g (m);
    if (queue.size() > 200) queue.clear();         // el celu quedó colgado: mejor saltar que atrasarse
    queue.push_back (p);
    notify();
}

bool PocketServer::Client::sendAll (const void* d, size_t n)
{
    auto* p = static_cast<const char*> (d);
    while (n > 0 && ! threadShouldExit())
    {
        const int r = sock->waitUntilReady (false, 500);
        if (r < 0) return false;
        if (r == 0) continue;
        const int w = rawSend (sock->getRawSocketHandle(), p, (int) juce::jmin (n, (size_t) 16384));
        if (w <= 0) return false;
        p += w; n -= (size_t) w;
    }
    return n == 0;
}

bool PocketServer::Client::sendFrame (int op, const void* d, size_t n)
{
    std::vector<char> f;
    f.reserve (n + 10);
    f.push_back ((char) (0x80 | op));
    if (n < 126) f.push_back ((char) n);
    else if (n < 65536) { f.push_back (126); f.push_back ((char) (n >> 8)); f.push_back ((char) n); }
    else { f.push_back (127); for (int i = 7; i >= 0; --i) f.push_back ((char) ((juce::uint64) n >> (i * 8))); }
    f.insert (f.end(), static_cast<const char*> (d), static_cast<const char*> (d) + n);
    return sendAll (f.data(), f.size());
}

void PocketServer::Client::handle (const juce::String& text)
{
    const auto v = juce::JSON::parse (text);
    const auto t = v["t"].toString();
    auto& p = owner.proc;
    if (t == "ref")         p.listenRef = (bool) v["v"];
    else if (t == "mono")   p.mono = (bool) v["v"];
    else if (t == "range")  p.range = juce::jlimit (0, numRanges - 1, (int) v["v"]);
    else if (t == "plat")   p.platform = juce::jlimit (0, numPlatforms - 1, (int) v["v"]);
    else if (t == "who")    p.who = juce::jlimit (0, 4, (int) v["v"]);
    else if (t == "tint")   p.tint = juce::jlimit (0, 4, (int) v["v"]);
    else if (t == "start")  { const double s = v["v"]; if (std::isfinite (s)) p.refStart = (float) juce::jlimit (0.0, 1.0, s); }
    else if (t == "note")   p.addNote (v["text"].toString(), (double) v["time"], (bool) v["ref"]);
    else if (t == "done")   p.setNoteDone ((int) v["id"], (bool) v["v"]);
    else if (t == "del")    p.removeNote ((int) v["id"]);
}

bool PocketServer::Client::readFrames()
{
    while (sock->waitUntilReady (true, 0) == 1)
    {
        unsigned char tmp[2048];
        const int r = sock->read (tmp, sizeof (tmp), false);
        if (r <= 0) return false;
        in.insert (in.end(), tmp, tmp + r);
        if (in.size() > 65536) return false;
    }
    for (;;)
    {
        if (in.size() < 2) return true;
        const int op = in[0] & 15;
        size_t len = in[1] & 127, at = 2;
        if ((in[1] & 128) == 0 || len == 127) return false;
        if (len == 126) { if (in.size() < 4) return true; len = (size_t) in[2] << 8 | in[3]; at = 4; }
        if (in.size() < at + 4 + len) return true;
        std::string s (len, 0);
        for (size_t i = 0; i < len; ++i) s[i] = (char) (in[at + 4 + i] ^ in[at + (i & 3)]);
        in.erase (in.begin(), in.begin() + (std::ptrdiff_t) (at + 4 + len));
        if (op == 8) return false;
        if (op == 9 && ! sendFrame (10, s.data(), s.size())) return false;
        if (op == 1 && juce::CharPointer_UTF8::isValidString (s.data(), (int) s.size()))
            handle (juce::String::fromUTF8 (s.data(), (int) s.size()));
    }
}

void PocketServer::Client::run()
{
    juce::MemoryOutputStream req;
    const auto t0 = juce::Time::getMillisecondCounter();
    while (! req.toString().contains ("\r\n\r\n"))
    {
        if (threadShouldExit() || req.getDataSize() > 16384 || juce::Time::getMillisecondCounter() - t0 > 5000) return;
        if (sock->waitUntilReady (true, 200) != 1) continue;
        char b[2048];
        const int r = sock->read (b, sizeof (b), false);
        if (r <= 0) return;
        req.write (b, (size_t) r);
    }

    const auto lines = juce::StringArray::fromLines (req.toString());
    const auto path = lines[0].fromFirstOccurrenceOf (" ", false, false).upToFirstOccurrenceOf (" ", false, false);
    juce::String wsKey;
    for (auto& l : lines)
        if (l.startsWithIgnoreCase ("Sec-WebSocket-Key:")) wsKey = l.fromFirstOccurrenceOf (":", false, false).trim();

    auto reply = [this] (const char* status, const char* type, const void* d, size_t n)
    {
        juce::String h;
        h << "HTTP/1.1 " << status << "\r\nContent-Type: " << type << "\r\nContent-Length: " << (juce::int64) n
          << "\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n";
        if (sendAll (h.toRawUTF8(), h.getNumBytesAsUTF8())) sendAll (d, n);
    };

    if (path.fromFirstOccurrenceOf ("?k=", false, false) != owner.key)
    {
        const char* msg = "Escaneá de nuevo el QR del plugin.";
        reply ("403 Forbidden", "text/plain; charset=utf-8", msg, std::strlen (msg));
        return;
    }
    if (wsKey.isEmpty())
    {
        const auto file = path.upToFirstOccurrenceOf ("?", false, false);
        if (file == "/pixel.woff2")      { reply ("200 OK", "font/woff2", BinaryData::Pixel_woff2, (size_t) BinaryData::Pixel_woff2Size); return; }
        if (file == "/rubik.woff2")      { reply ("200 OK", "font/woff2", BinaryData::Rubik_woff2, (size_t) BinaryData::Rubik_woff2Size); return; }
        if (file == "/rubikblack.woff2") { reply ("200 OK", "font/woff2", BinaryData::RubikBlack_woff2, (size_t) BinaryData::RubikBlack_woff2Size); return; }
        reply ("200 OK", "text/html; charset=utf-8", BinaryData::index_html, (size_t) BinaryData::index_htmlSize);
        return;
    }

    unsigned char dig[20];
    sha1 (wsKey + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11", dig);
    juce::String h;
    h << "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: "
      << juce::Base64::toBase64 (dig, 20) << "\r\n\r\n";
    if (! sendAll (h.toRawUTF8(), h.getNumBytesAsUTF8())) return;

    ++owner.proc.listeners;
    live = true;
    juce::uint32 lastState = 0;
    int sentRevision = 0;
    bool ok = true;
    while (ok && ! threadShouldExit())
    {
        ok = readFrames();
        const auto now = juce::Time::getMillisecondCounter();
        if (ok && now - lastState > 150)
        {
            lastState = now;
            const auto s = owner.proc.stateJson();
            ok = sendFrame (1, s.toRawUTF8(), s.getNumBytesAsUTF8());

            const int rev = owner.proc.notesRevision;
            if (ok && rev != sentRevision)
            {
                sentRevision = rev;
                const auto n = owner.proc.notesJson();
                ok = sendFrame (1, n.toRawUTF8(), n.getNumBytesAsUTF8());
            }
        }
        for (;;)
        {
            Packet p;
            { const std::lock_guard<std::mutex> g (m); if (! queue.empty()) { p = queue.front(); queue.pop_front(); } }
            if (p == nullptr || ! ok) break;
            ok = sendFrame (2, p->data(), p->size());
        }
        if (ok) wait (10);
    }
    live = false;
    --owner.proc.listeners;
}
