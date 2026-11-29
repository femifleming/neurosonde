#include "Bank.h"
#include "../../core/Module.h"
#include "Speak.h"
#include "G2P.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <sys/stat.h>

namespace sb {

static bool exists (const std::string& p) { struct stat s; return ::stat (p.c_str(), &s) == 0; }

static std::string readAll (const std::string& p)
{
    std::string out;
    FILE* f = std::fopen (p.c_str(), "rb");
    if (! f) return out;
    char buf[65536];
    size_t n;
    while ((n = std::fread (buf, 1, sizeof buf, f)) > 0) out.append (buf, n);
    std::fclose (f);
    return out;
}

// 16-bit PCM WAV (mono, or the first channel) -> samples; the rate must be 22.05 kHz (push-spreek.sh makes it so)
static bool readWav16 (const std::string& path, std::vector<int16_t>& out)
{
    const std::string d = readAll (path);
    if (d.size() < 44 || std::memcmp (d.data(), "RIFF", 4) != 0) return false;
    size_t p = 12;
    int ch = 1, bits = 16;
    while (p + 8 <= d.size())
    {
        uint32_t len; std::memcpy (&len, d.data() + p + 4, 4);
        if (std::memcmp (d.data() + p, "fmt ", 4) == 0 && p + 24 <= d.size())
        {
            uint16_t c, b; std::memcpy (&c, d.data() + p + 10, 2); std::memcpy (&b, d.data() + p + 22, 2);
            ch = std::max<int> (1, c); bits = b;
        }
        else if (std::memcmp (d.data() + p, "data", 4) == 0)
        {
            if (bits != 16) return false;
            const size_t n = std::min<size_t> (len, d.size() - p - 8) / (size_t) (2 * ch);
            out.resize (n);
            const int16_t* s = (const int16_t*) (d.data() + p + 8);
            for (size_t i = 0; i < n; ++i) out[i] = s[i * (size_t) ch];
            return true;
        }
        p += 8 + len + (len & 1);
    }
    return false;
}

// every clip at the same speech loudness (-16 dBFS rms, as tools/render.* level the rendered banks)
static void toS16 (const std::vector<float>& x, std::vector<int16_t>& out)
{
    double ss = 0;
    for (float v : x) ss += (double) v * v;
    const float rms = x.empty() ? 0.0f : (float) std::sqrt (ss / (double) x.size());
    const float g = rms > 1.0e-5f ? std::min (6.0f, 0.158f / rms) : 1.0f;
    out.resize (x.size());
    for (size_t i = 0; i < x.size(); ++i)
    {
        const float v = std::max (-1.0f, std::min (1.0f, x[i] * g));
        out[i] = (int16_t) std::lrint (v * 32767.0f);
    }
}

static std::string lowerTrim (std::string s)
{
    s = sm::G2P::lower (s);
    while (! s.empty() && s.back() == ' ') s.pop_back();
    size_t b = 0; while (b < s.size() && s[b] == ' ') ++b;
    return s.substr (b);
}

BankMaker::~BankMaker()
{
    quit.store (true);
    if (th.joinable()) th.join();
}

void BankMaker::start (const std::string& r, sm::Planner* p)
{
    root = r;
    plan = p;
    if (! th.joinable()) th = std::thread ([this] { tf::threadBackground(); run(); });
}

bool BankMaker::loadItems()
{
    const std::string t = readAll (root + "/data/items.tsv");
    if (t.empty()) return false;
    rows.clear();
    size_t p = 0;
    while (p < t.size())
    {
        size_t e = t.find ('\n', p);
        if (e == std::string::npos) e = t.size();
        std::string line = t.substr (p, e - p);
        p = e + 1;
        std::vector<std::string> f;
        size_t q = 0;
        while (true) { size_t k = line.find ('\t', q); f.push_back (line.substr (q, k == std::string::npos ? std::string::npos : k - q)); if (k == std::string::npos) break; q = k + 1; }
        if (f.size() < 5 || f[3].empty()) continue;
        rows.push_back ({ f[0], f[2], f[3], f[4], std::atoi (f[1].c_str()) });
    }
    return ! rows.empty();
}

std::unique_ptr<Bank> BankMaker::build (int unit, bool female, bool withPool, const Bank* reuse)
{
    auto b = std::make_unique<Bank>();
    b->unit = unit;
    b->female = female;
    // which rows: the lesson (words, sentences, dialog), then words of the earlier lessons (newest first, up to 120)
    std::vector<int> pick;
    for (int i = 0; i < (int) rows.size(); ++i)
        if (rows[(size_t) i].unit == unit && (rows[(size_t) i].kind == "w" || rows[(size_t) i].kind == "s" || rows[(size_t) i].kind == "d")) pick.push_back (i);
    if (withPool)
    {
        int extra = 0;
        for (int u = unit - 1; u >= 0 && extra < 120; --u)
            for (int i = 0; i < (int) rows.size() && extra < 120; ++i)
                if (rows[(size_t) i].unit == u && (rows[(size_t) i].kind == "w" || rows[(size_t) i].kind == "w0")) { pick.push_back (i); ++extra; }
    }
    const std::string voiceDir = root + (female ? "/voice-female" : "/voice");
    const bool recorded = exists (voiceDir + "/onsets.tsv");
    std::map<std::string, std::vector<int>> recOnsets;
    if (recorded)
    {
        const std::string t = readAll (voiceDir + "/onsets.tsv");
        size_t p = 0;
        while (p < t.size())
        {
            size_t e = t.find ('\n', p); if (e == std::string::npos) e = t.size();
            std::string line = t.substr (p, e - p); p = e + 1;
            size_t tab = line.find ('\t');
            if (tab == std::string::npos) continue;
            std::vector<int> o; size_t q = tab + 1;
            while (q < line.size()) { size_t c = line.find (',', q); o.push_back (std::atoi (line.substr (q, c == std::string::npos ? std::string::npos : c - q).c_str())); if (c == std::string::npos) break; q = c + 1; }
            recOnsets[line.substr (0, tab)] = o;
        }
    }
    b->recorded = recorded;
    const float f0 = female ? 200.0f : 110.0f, formant = female ? 1.17f : 1.0f;
    int done = 0;
    for (int ri : pick)
    {
        if (quit.load() || wantUnit.load() != unit || wantFemale.load() != female) return nullptr;
        const Row& r = rows[(size_t) ri];
        BItem it;
        it.kind = r.kind; it.id = r.id; it.nl = r.nl; it.en = r.en; it.unit = r.unit;
        // reuse what the previous bank already made
        const BItem* old = nullptr;
        if (reuse) for (const auto& o : reuse->items) if (o.id == r.id) { old = &o; break; }
        if (old) { it.nlS = old->nlS; it.enS = old->enS; it.onsets = old->onsets; }
        else if (recorded && readWav16 (voiceDir + "/nl/" + r.id + ".wav", it.nlS))
        {
            readWav16 (voiceDir + "/en/" + r.id + ".wav", it.enS);
            auto o = recOnsets.find (r.id);
            if (o != recOnsets.end()) it.onsets = o->second; else it.onsets.push_back (0);
        }
        else
        {
            auto s = sm::speak (r.nl, sm::Lang::NL, kBankRate, f0, formant, 1.0f);
            if (s.samples.empty()) continue;
            toS16 (s.samples, it.nlS);
            it.onsets = s.onsets.empty() ? std::vector<int> { 0 } : s.onsets;
            if (! r.en.empty())
            {
                auto e = sm::speak (r.en, sm::Lang::EN, kBankRate, f0, formant, 1.0f);
                toS16 (e.samples, it.enS);
            }
        }
        size_t q = 0;
        while (q < it.nl.size()) { size_t sp = it.nl.find (' ', q); std::string w = it.nl.substr (q, sp == std::string::npos ? std::string::npos : sp - q); if (! w.empty()) it.words.push_back (w); if (sp == std::string::npos) break; q = sp + 1; }
        b->items.push_back (std::move (it));
        ++done;
        madeItems.store (done);
        progress.store ((float) done / (float) std::max<size_t> (1, pick.size()));
    }
    for (int i = 0; i < (int) b->items.size(); ++i)
    {
        const auto& it = b->items[(size_t) i];
        b->pool.push_back (i);
        if (it.unit == unit)
        {
            const int k = it.kind == "w" ? 0 : it.kind == "s" ? 1 : it.kind == "d" ? 2 : -1;
            if (k >= 0) { b->lesson[k].push_back (i); b->lesson[3].push_back (i); }
        }
        if (it.kind == "w" || it.kind == "w0")
        {
            std::string w = lowerTrim (it.nl);
            if (! b->byWord.count (w)) b->byWord[w] = i;
            for (const char* a : { "de ", "het ", "een " })
                if (w.compare (0, std::strlen (a), a) == 0 && ! b->byWord.count (w.substr (std::strlen (a)))) b->byWord[w.substr (std::strlen (a))] = i;
        }
    }
    b->complete = withPool;
    return b;
}

void BankMaker::publish (std::unique_ptr<Bank> b)
{
    b->seq = seqNext++;
    // the planner's LES source reads the same items
    auto t = std::make_shared<sm::BankTexts>();
    for (const auto& it : b->items) t->items.push_back ({ it.nl, it.en });
    for (int k = 0; k < 4; ++k) t->lesson[k] = b->lesson[k];
    if (plan) plan->setBankTexts (t);
    cur.store (b.get(), std::memory_order_release);
    all.push_back (std::move (b));
}

void BankMaker::run()
{
    // wait for the data folder (the screen copies it from the APK on first open)
    while (! quit.load())
    {
        if (loadItems()) break;
        std::this_thread::sleep_for (std::chrono::milliseconds (400));
    }
    if (quit.load()) return;
    dataFound.store (true);
    state.store (1);
    sm::G2P::get().preload();
    int madeUnit = -1; bool madeFemale = false, madePool = false;
    while (! quit.load())
    {
        const int u = wantUnit.load();
        const bool f = wantFemale.load();
        if (u != madeUnit || f != madeFemale || ! madePool)
        {
            state.store (2);
            const bool first = u != madeUnit || f != madeFemale;
            const Bank* prev = cur.load();
            auto b = build (u, f, ! first, (prev && prev->female == f) ? prev : nullptr);
            if (b)
            {
                publish (std::move (b));
                madeUnit = u; madeFemale = f; madePool = ! first;
            }
            state.store (3);
        }
        // free banks the audio thread has moved past
        const uint32_t a = ack.load();
        all.erase (std::remove_if (all.begin(), all.end(), [&] (const std::unique_ptr<Bank>& x) {
            return x.get() != cur.load() && x->seq < a; }), all.end());
        std::this_thread::sleep_for (std::chrono::milliseconds (100));
    }
}

} // namespace sb
