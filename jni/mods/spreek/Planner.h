// Spreekbuis — utterance planning for the speech computer (tablet port: no JUCE). Speech sources (dictionary,
// alphabet, keyboard, Markov, lettrism, lists, the word bank's lesson), prosody (durations, accents, declination),
// and a lock-free queue feeding the audio thread. The prosody (buildUtterance) and every source are the
// original's; only the thread, the queue, files and strings are plain C++ here.
#pragma once
#include "G2P.h"
#include <atomic>
#include <array>
#include <condition_variable>
#include <map>
#include <mutex>
#include <random>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace sm {

constexpr int kMaxSegs = 256;
constexpr int kMaxWords = 40;
constexpr int kWordChars = 32;

enum : uint8_t { kSegWordStart = 2, kSegNoAsp = 1, kSegFinal = 8 };

struct Seg {
    int16_t ph = 0;
    uint8_t stress = 0;
    uint8_t flags = 0;
    uint8_t word = 0;
    float dur = 0;
    float f0a = 0;
    float f0b = 0;
};

struct Utterance {
    int n = 0;
    Seg seg[kMaxSegs];
    int nWords = 0;
    char words[kMaxWords][kWordChars] {};
    char text[160] {};
    uint32_t gen = 0;
    uint32_t key = 0;
    float totalMs = 0;
};

enum class Source { Dict = 0, Alpha, Keyb, Markov, Lettr, List, Les };

struct BankTexts {
    std::vector<std::pair<std::string, std::string>> items;   // nl, en
    std::vector<int> lesson[4];                               // words, sentences, dialog, all
};

void buildUtterance (const std::vector<WordPh>& words, Utterance& u, const std::string& text);

class Planner {
public:
    // dataDir holds lists/list01.txt .. list99.txt (made with defaults on first use) and keyb.txt (typed text)
    explicit Planner (const std::string& dataDir);
    ~Planner();

    std::atomic<int> lang { 1 }, source { 0 }, listNum { 1 }, order { 0 };
    std::atomic<int> lesSet { 0 };

    // audio thread
    bool pop (Utterance& out);
    void discardStale();
    uint32_t settingsKey() const
    {
        const uint32_t s = (uint32_t) source.load();
        return (uint32_t) lang.load() | (s << 2) | ((uint32_t) listNum.load() << 6) | ((uint32_t) order.load() << 13)
             | (s == 2 ? (kbVersion.load() & 0xffffu) << 14
                : s == 6 ? (((bankVersion.load() << 2) | (uint32_t) (lesSet.load() & 3)) & 0xffffu) << 14 : 0u);
    }
    bool urgentPending() const { return urgentState.load() == 2; }
    bool urgentWaiting() const { return urgentRequested.load() && urgentState.load() != 2; }
    bool popUrgent (Utterance& out);
    void requestItem (int item) { itemWanted.store (item); }
    bool popItem (Utterance& out, int item);
    // audio thread, lock-free: the screen wrote keyb.txt (1 = new text for KEYB, 2 = say it now) / edited lists
    void requestKeyboard (int how) { keybReq.store (how); }
    void requestLists() { listsReq.store (1); }

    // any thread
    void setKeyboardText (const std::string& t);
    std::string getKeyboardText() const;
    void speakNow (const std::string& t);
    void setBankTexts (std::shared_ptr<const BankTexts> t);
    std::vector<std::string> getList (int n) const;

    // synchronous (tests)
    void makeNext (Utterance& u);
    void start();

private:
    void run();
    void step();
    std::string markovPhrase (Lang l);
    std::string lettrism (Lang l, std::vector<WordPh>& out);
    void ensureMarkov (Lang l);
    void ensureLists();
    void loadKeyboardFile (bool speak);

    std::string dir;
    static constexpr int kQ = 8;
    std::array<Utterance, kQ> slots;
    std::atomic<int> rd { 0 }, wr { 0 };   // SPSC ring indices (monotonic)
    std::atomic<uint32_t> gen { 1 };
    int lastLang = -1, lastSource = -1, lastList = -1, lastOrder = -1, lastLesSet = -1;
    uint32_t lastBankVersion = 0;
    std::atomic<uint32_t> bankVersion { 0 };
    Utterance itemUtt;
    std::atomic<int> itemWanted { -1 }, itemMade { -1 };
    int itemLang = -1; uint32_t itemBankVersion = 0;
    std::atomic<int> itemState { 0 };
    mutable std::mutex bankMutex;
    std::shared_ptr<const BankTexts> bankTexts;
    std::shared_ptr<const BankTexts> getBankTexts() const { std::lock_guard<std::mutex> l (bankMutex); return bankTexts; }
    std::string lastKeyb;

    Utterance urgent;
    std::atomic<int> urgentState { 0 };
    std::atomic<bool> urgentRequested { false };
    std::atomic<uint32_t> kbVersion { 0 };
    std::string urgentText;
    std::mutex urgentMutex;
    std::atomic<int> keybReq { 0 }, listsReq { 0 };

    mutable std::mutex textMutex;
    std::string keyboardText;

    mutable std::mutex listMutex;
    std::map<int, std::vector<std::string>> lists;
    int listPos = 0, alphaPos = 0;

    std::map<std::string, std::vector<std::string>> markov[2];
    std::vector<std::string> markovStarts[2];
    bool markovBuilt[2] { false, false };
    std::mt19937 rng { 1234567u };

    std::thread th;
    std::atomic<bool> quit { false };
    std::mutex waitMutex;
    std::condition_variable cv;
};

} // namespace sm
