#pragma once
#include "Processor.h"
#include <deque>
#include <mutex>

// Servidor HTTP + WebSocket mínimo dentro del plugin. Solo red local, con clave por sesión.
class PocketServer : private juce::Thread
{
public:
    explicit PocketServer (PocketRefProcessor&);
    ~PocketServer() override;

    juce::String getUrl() const;                   // vacío si no hay red
    void nextAddress();                            // si la compu tiene varias redes
    int getPort() const { return port; }
    juce::String getKey() const { return key; }
    std::atomic<bool> paused { false };            // para las pruebas

private:
    using Packet = std::shared_ptr<const std::vector<char>>;

    class Client : public juce::Thread
    {
    public:
        Client (PocketServer& s, juce::StreamingSocket* k) : Thread ("PocketRef client"), owner (s), sock (k) {}
        ~Client() override { signalThreadShouldExit(); sock->close(); stopThread (4000); }
        void run() override;
        void push (const Packet&);
        std::atomic<bool> live { false };

    private:
        bool sendAll (const void*, size_t);
        bool sendFrame (int opcode, const void*, size_t);
        bool readFrames();
        void handle (const juce::String&);
        PocketServer& owner;
        std::unique_ptr<juce::StreamingSocket> sock;
        std::mutex m;
        std::deque<Packet> queue;
        std::vector<unsigned char> in;
    };

    void run() override;
    void pump();

    struct Pump : juce::Thread
    {
        explicit Pump (PocketServer& s) : Thread ("PocketRef pump"), o (s) {}
        void run() override { while (! threadShouldExit()) { o.pump(); wait (3); } }
        PocketServer& o;
    };

    PocketRefProcessor& proc;
    juce::StreamingSocket listener;
    juce::CriticalSection clientsLock;
    juce::OwnedArray<Client> clients;
    juce::String key;
    int port = 0;
    std::atomic<int> addressIndex { 0 };
    juce::uint32 seq = 0;
    std::vector<float> pumpBuf;
    Pump pumpThread { *this };
};
