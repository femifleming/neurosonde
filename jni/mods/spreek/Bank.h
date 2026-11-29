// Spreekbuis word bank for the tablet. The course items (assets/spreek/items.tsv, from ~/spreek/data/items.json)
// are spoken by the built-in Klatt voice (the speech computer's own), or by a rendered voice bank if one was pushed
// to /sdcard/Tafel/Spreekbuis/voice[-female] (tests/push-spreek.sh: 22.05 kHz mono WAV per item + onsets.tsv).
// Only what is played is made: the lesson first, then a pool of words from the earlier lessons.
#pragma once
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "Planner.h"

namespace sb {

constexpr double kBankRate = 22050.0;

struct BItem {
    std::string kind, id, nl, en;
    int unit = 0;
    std::vector<int16_t> nlS, enS;   // 22.05 kHz mono
    std::vector<int> onsets;         // word onsets in nlS frames
    std::vector<std::string> words;  // nl split on spaces (karaoke)
};

struct Bank {
    std::vector<BItem> items;
    std::vector<int> pool;            // offered to the cloud and the keys
    std::vector<int> lesson[4];       // words, sentences, dialog, all
    std::map<std::string, int> byWord;
    int unit = 1;
    bool female = false, recorded = false, complete = false;
    uint32_t seq = 0;
};

// Builds banks on its own thread whenever the wanted lesson / voice changes; the audio thread reads current().
class BankMaker {
public:
    BankMaker() = default;
    ~BankMaker();
    void start (const std::string& root, sm::Planner* planner);   // root = /sdcard/Tafel/Spreekbuis
    void want (int unit, bool female) { wantUnit.store (unit); wantFemale.store (female); }
    const Bank* current() const { return cur.load (std::memory_order_acquire); }
    void acknowledge (const Bank* b) { if (b) ack.store (b->seq); }   // audio thread: no longer reads older banks
    // status for the screen: 0 waiting for data, 1 loading the dictionaries, 2 speaking items, 3 ready
    std::atomic<int> state { 0 };
    std::atomic<float> progress { 0 };
    std::atomic<int> madeItems { 0 };
    std::atomic<bool> dataFound { false };

private:
    void run();
    bool loadItems();
    std::unique_ptr<Bank> build (int unit, bool female, bool withPool, const Bank* reuse);
    void publish (std::unique_ptr<Bank> b);
    struct Row { std::string kind, id, nl, en; int unit; };
    std::vector<Row> rows;
    std::string root;
    sm::Planner* plan = nullptr;
    std::thread th;
    std::atomic<bool> quit { false };
    std::atomic<int> wantUnit { 1 };
    std::atomic<bool> wantFemale { false };
    std::atomic<const Bank*> cur { nullptr };
    std::atomic<uint32_t> ack { 0 };
    std::vector<std::unique_ptr<Bank>> all;   // owned here; old ones freed once the audio thread moved past them
    uint32_t seqNext = 1;
};

} // namespace sb
