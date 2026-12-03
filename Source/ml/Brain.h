// Neurosonde — the brain: one per process, shared by every plug-in instance and the app in that process, and with
// other processes through a brain file (federated delta merging under a file lock).
//
//   audio threads ──(lock-free rings of analysed frames)──▶ trainer thread ──(double-buffered snapshot)──▶ inference
//
// The trainer standardises features (running statistics), keeps a replay reservoir (protection against catastrophic
// forgetting), trains the conditional VAE every few frames, the latent GRU on replayed sequences, the echo state
// network's RLS readout and the SOM on the live latent stream, and keeps consolidating from replay when the input is
// quiet ("sleep"). Weights are published to the audio side ten times a second.
#pragma once
#include "Models.h"
#include "Lab.h"
#include "SlowDreamer.h"   // (1.3 slow dreamer)
#include "../dsp/Analysis.h"
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <memory>
#include <fstream>
#include <chrono>
#include <set>
#include <numeric>
#include <sstream>
#include <filesystem>
#include <ctime>
#if defined(_WIN32)
 // the C runtime's file locking: no <windows.h> in a header everything includes (its macros, near, far, IN, OUT,
 // small ..., break ordinary code)
 #include <io.h>
 #include <fcntl.h>
 #include <share.h>
 #include <sys/locking.h>
 #include <sys/stat.h>
#else
 #include <sys/file.h>
 #include <fcntl.h>
 #include <unistd.h>
#endif

namespace ns::ml
{
/** a path from a UTF-8 string (on Windows a narrow string would be read in the ANSI code page) */
inline std::filesystem::path fsPath (const std::string& s)
{
   #if defined(_WIN32)
    return std::filesystem::path (std::u8string (s.begin(), s.end()));
   #else
    return std::filesystem::path (s);
   #endif
}

/** an exclusive lock on a file, held for its lifetime (flock on the Mac and Linux, LockFileEx on Windows): the
    brain file is merged by every process that uses it */
struct FileLock
{
   #if defined(_WIN32)
    int fd = -1; bool locked = false;
    explicit FileLock (const std::string& path)
    {
        if (_wsopen_s (&fd, fsPath (path).wstring().c_str(), _O_CREAT | _O_RDWR | _O_BINARY, _SH_DENYNO, _S_IREAD | _S_IWRITE) != 0) { fd = -1; return; }
        // _LK_LOCK retries for about 10 s before it gives up; keep trying (another process holds the brain)
        for (int k = 0; k < 30 && ! locked; ++k) { _lseek (fd, 0, SEEK_SET); locked = _locking (fd, _LK_LOCK, 1) == 0; }
    }
    ~FileLock() { if (fd >= 0) { if (locked) { _lseek (fd, 0, SEEK_SET); _locking (fd, _LK_UNLCK, 1); } _close (fd); } }
    bool ok() const { return fd >= 0 && locked; }
   #else
    int fd = -1;
    explicit FileLock (const std::string& path) { fd = ::open (path.c_str(), O_CREAT | O_RDWR, 0644); if (fd >= 0) ::flock (fd, LOCK_EX); }
    ~FileLock() { if (fd >= 0) { ::flock (fd, LOCK_UN); ::close (fd); } }
    bool ok() const { return fd >= 0; }
   #endif
    FileLock (const FileLock&) = delete; FileLock& operator= (const FileLock&) = delete;
};

/** single-producer single-consumer ring (wait-free on both sides) */
template <typename T, size_t Cap>
struct SpscRing
{
    std::array<T, Cap> buf {};
    std::atomic<size_t> head { 0 }, tail { 0 };
    bool push (const T& v)
    {
        const size_t h = head.load (std::memory_order_relaxed), n = (h + 1) % Cap;
        if (n == tail.load (std::memory_order_acquire)) return false;
        buf[h] = v; head.store (n, std::memory_order_release); return true;
    }
    bool empty() const { return head.load (std::memory_order_acquire) == tail.load (std::memory_order_acquire); }
    bool pop (T& v)
    {
        const size_t t = tail.load (std::memory_order_relaxed);
        if (t == head.load (std::memory_order_acquire)) return false;
        v = buf[t]; tail.store ((t + 1) % Cap, std::memory_order_release); return true;
    }
};

/** what an audio thread sends for each analysed frame */
struct FeedItem
{
    float x[kFeat];          // raw (unstandardised) features
    float harm[kHarm];
    float noise[kNoise];     // dB
    float cond[kCond];
    float voiced = 0;
    bool learn = true;       // false: only observed, not learned (frozen / below gate)
    float spat[kSpatial] {}; // raw spatial features
    bool hasSpat = false;    // the input was stereo (and not silent)
    float room[kRoom] {};    // raw room features (dsp/Room.h)
    bool hasRoom = false;    // the room analysis has something to say (input present, decays measured)
};

/** everything the audio side needs to run the network, copied from the trainer */
struct Snapshot
{
    VAE vae; LatentGRU gru; EchoState esn; SOM som; SpatialNet spatial; RoomNet room;
    RunningNorm feat, noise, spat, roomN;
    uint64_t steps = 0, frames = 0, spatSteps = 0, roomSteps = 0;
    Arch arch = Arch::Medium;   // the size of these networks
    uint64_t archEpoch = 0;     // counts size switches: a reader carrying state from hop to hop (the GRU's memory, the
                                // reservoir's state) starts it again when this changes, the sizes may differ
    SlowSnap slow;   // (1.3 slow dreamer)
};

struct Stats
{
    std::atomic<uint64_t> vaeSteps { 0 }, gruSteps { 0 }, framesSeen { 0 }, framesLearned { 0 }, esnUpdates { 0 };
    std::atomic<float> recon { 0 }, kl { 0 }, harm { 0 }, gruNll { 0 }, esnErr { 0 }, surprise { 0 }, beta { 0 }, lr { 0 }, spatNll { 0 };
    std::atomic<uint64_t> spatSteps { 0 }, spatFrames { 0 };
    // held-out evaluation (every 10th learned frame is never trained on): generalisation, not just fit
    std::atomic<float> trainRecon { 0 }, valRecon { 0 }, spatValNll { 0 }, spatCoverage { 0 };
    std::atomic<int> activeUnits { 0 }, holdout { 0 };
    std::array<std::atomic<float>, 16> unitVar {};   // Cov_x E_q[z_u] per latent dimension (Burda et al. 2016)
    float evTrainHist[128] {}, evValHist[128] {}; std::atomic<int> evalPos { 0 };   // the same eval-mode loss on both sets
    std::atomic<int> lastBmu { -1 }, replaySize { 0 }, merges { 0 };
    std::atomic<uint64_t> roomFrames { 0 }, roomSteps { 0 }; std::atomic<float> roomNll { 0 };
    std::atomic<bool> sleeping { false };
    // ---- health (1.3): what failed and what was done about it, for the health panel. Nothing here is estimated: each
    // counter is bumped where the event happens.
    struct Health
    {
        std::atomic<uint64_t> rejectedFrames { 0 };    // feed items with a non-finite value, never learned from
        std::atomic<uint64_t> vaeRestores { 0 }, gruResets { 0 }, spatResets { 0 }, roomResets { 0 };
        std::atomic<uint64_t> esnResets { 0 }, somRepairs { 0 }, normRepairs { 0 }, publishSkips { 0 }, syncSkips { 0 };
        std::atomic<uint64_t> audioRecoveries { 0 };   // the audio side found a non-finite latent / state and reset it
        std::atomic<uint64_t> lastStepMs { 0 }, lastPublishMs { 0 }, lastSyncMs { 0 }, lastFrameMs { 0 };   // steady-clock ms
        std::atomic<bool> modelValid { true }, loadDamaged { false };
        std::atomic<int> trainerUs { 0 };              // the last training step's duration (µs)
        std::atomic<uint64_t> modelBytes { 0 };        // the trainer's own structures (weights, Adam moments, replay,
                                                       // held-out, sequences, reservoir), summed from their sizes
        uint64_t recoveries() const { return vaeRestores + gruResets + spatResets + roomResets + esnResets + somRepairs + normRepairs + audioRecoveries; }
    } health;
    static uint64_t nowMs() { return (uint64_t) std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::steady_clock::now().time_since_epoch()).count(); }
    // loss history for the UI (written by the trainer, read approximately by the UI)
    static constexpr int kHist = 256;
    float reconHist[kHist] {}, gruHist[kHist] {};
    std::atomic<int> histPos { 0 };
    /** a brain of another size was loaded: what was measured of the previous one no longer applies (the health
        counters stay: they are the session's) */
    void resetLearning()
    {
        vaeSteps = 0; gruSteps = 0; framesLearned = 0; esnUpdates = 0; spatSteps = 0; spatFrames = 0; roomFrames = 0; roomSteps = 0;
        for (auto* a : { &recon, &kl, &harm, &gruNll, &esnErr, &surprise, &beta, &lr, &spatNll, &trainRecon, &valRecon, &spatValNll, &spatCoverage, &roomNll }) a->store (0);
        for (auto& u : unitVar) u.store (0);
        activeUnits = 0; holdout = 0; replaySize = 0; lastBmu = -1;
        std::fill (std::begin (reconHist), std::end (reconHist), 0.0f); std::fill (std::begin (gruHist), std::end (gruHist), 0.0f);
        std::fill (std::begin (evTrainHist), std::end (evTrainHist), 0.0f); std::fill (std::begin (evValHist), std::end (evValHist), 0.0f);
        histPos = 0; evalPos = 0;
        health.trainerUs = 0;
    }
};

class Brain
{
public:
    static constexpr uint32_t kMagic = 0x3142534e;   // "NSB1"
    /** 3: + the size (small / medium / large) after the shape hash. A medium brain is still written as version 2, byte
        for byte the 1.3 layout (a version-2 file has no size field and is medium by definition), so 1.3 and earlier
        processes sharing the brain folder keep reading and merging it. Small and large are version 3, in their own
        files (brain-small.nsb, brain-large.nsb), which older builds never open. */
    static constexpr uint32_t kVersion = 3;
    static constexpr uint32_t kVersionMedium = 2;   // 2: + spatial network (1.1); the medium layout ever since

    struct Settings
    {
        std::atomic<float> plasticity { 1.0f };     // learning-rate scale (0 = frozen)
        std::atomic<float> sleepRate { 0.25f };     // consolidation speed when idle (0..1)
        std::atomic<float> betaMax { 0.2f };        // KL weight ceiling
        std::atomic<bool> frozen { false };
        std::atomic<bool> intensive { false };      // files being fed: train as fast as possible
    } settings;
    Stats stats;
    Lab lab;   // instrumentation of the training, for the lab page (ml/Lab.h)

    /** the brain of `folder`, at the size the folder's setting asks for (brain-size.txt; none: medium, as before).
        runTrainer false: no trainer thread (benchmarks; tests drive it with trainFor) */
    explicit Brain (std::string folder, bool runTrainer = true) : dir (std::move (folder))
    {
        arch = readArchSetting (dir); archNow = (int) arch;
        initModels (1234);
        load (brainFile());
        publish (true);
        if (runTrainer) { running = true; worker = std::thread ([this] { run(); }); }
    }
    ~Brain()
    {
        running = false; cv.notify_all();
        if (worker.joinable()) worker.join();
        sync();
    }

    // ---- the size (architecture) ----------------------------------------------------------------------------------
    /** Each size keeps its own brain in its own file, and its own memories, in the same folder. Nothing of one size is
        ever read as, merged into or overwritten by another: */
    static std::string brainFileName (Arch a) { return a == Arch::Medium ? "brain.nsb" : std::string ("brain-") + archName (a) + ".nsb"; }
    static std::string memoriesFolderName (Arch a) { return a == Arch::Medium ? "memories" : std::string ("memories-") + archName (a); }
    static std::string lockFileName (Arch a) { return a == Arch::Medium ? "brain.lock" : std::string ("brain-") + archName (a) + ".lock"; }
    /** the setting shared by everything that uses the folder (every instance and app, in every process) */
    static constexpr const char* kSizeFile = "brain-size.txt";
    static Arch readArchSetting (const std::string& folder)
    {
        std::ifstream f (fsPath (folder + "/" + kSizeFile)); std::string w;
        if (! (f >> w)) return Arch::Medium;
        return archFromName (w, Arch::Medium);
    }
    static bool writeArchSetting (const std::string& folder, Arch a)
    {
        mkdirs (folder);
        const std::string path = folder + "/" + kSizeFile, tmp = path + ".tmp";
        { std::ofstream o (fsPath (tmp)); if (! o) return false; o << archName (a) << "\n"; if (! o) return false; }
        std::error_code ec; std::filesystem::rename (fsPath (tmp), fsPath (path), ec);
        return ! ec;
    }
    /** what a brain file is, from its header alone: its size and how many steps it learned (false: not a brain file) */
    static bool peekFile (const std::string& path, Arch& a, uint64_t& steps)
    {
        std::ifstream i (fsPath (path), std::ios::binary);
        uint32_t h[3] {}; i.read ((char*) h, sizeof (h));
        if (! i || h[0] != kMagic) return false;
        if (h[1] == kVersionMedium) a = Arch::Medium;
        else if (h[1] == kVersion) { uint32_t id = 0; i.read ((char*) &id, 4); if (! i || id >= (uint32_t) kArchCount) return false; a = (Arch) id; }
        else return false;
        i.read ((char*) &steps, 8);
        return (bool) i;
    }
    Arch architecture() const { return (Arch) archNow.load(); }
    uint64_t architectureEpoch() const { return archEpochN.load(); }
    std::string brainFile() const { return dir + "/" + brainFileName (architecture()); }
    std::string memoriesFolder() const { return dir + "/" + memoriesFolderName (architecture()); }
    /** Switch every user of this brain to another size (any thread but an audio thread; the UI asks first). This
        size's brain is saved to its own file (merged with what other processes learned), then the other size's own
        file is loaded, or a new brain of that size starts (written at once, so other processes switching too start
        from the same one). The audio threads keep playing the old networks until the new ones are published: no gap.
        share: also write the folder's setting, so every other process using the folder follows within a second.
        Returns false (nothing changed) while offline training runs. */
    bool setArchitecture (Arch a, bool share = true)
    {
        {
            std::lock_guard<std::mutex> sw (switchLock);
            if (! switchTo (a)) return false;
            if (share) writeArchSetting (dir, a);
        }
        publish (true);
        return true;
    }
    bool offlineTrainingRunning() const { return offlineRunning.load(); }
    /** the model lock for any thread but the trainer's: the trainer, which takes it again and again, stands back while
        someone waits for it (a mutex need not be fair: a switch could otherwise wait seconds behind a busy trainer) */
    std::unique_lock<std::mutex> lockModel()
    {
        lockWanted.fetch_add (1);
        std::unique_lock<std::mutex> l (modelLock);
        lockWanted.fetch_sub (1);
        return l;
    }
    /** tests only: hold the switch this long (with every lock it takes held), to show the audio never waits for it */
    std::atomic<int> debugSwitchDelayMs { 0 };
    std::atomic<bool> debugInSwitchHold { false };   // (tests only: true while that hold runs, so a test measures inside it)
    /** the last switch: how long it waited for the model, and how long it took in all (save, make, load) */
    std::atomic<float> lastSwitchWaitMs { 0 }, lastSwitchMs { 0 };

    // ---- feeders (one per plug-in instance) ----
    using Ring = SpscRing<FeedItem, 2048>;
    std::shared_ptr<Ring> addFeeder() { auto r = std::make_shared<Ring>(); std::lock_guard<std::mutex> l (feedLock); feeders.push_back (r); return r; }
    void removeFeeder (const std::shared_ptr<Ring>& r) { std::lock_guard<std::mutex> l (feedLock); feeders.erase (std::remove (feeders.begin(), feeders.end(), r), feeders.end()); }

    // ---- inference side ----
    /** The audio thread calls acquire() once per hop and release() when done with the snapshot. */
    /** Readers (every instance's audio thread, the UI, file jobs) count themselves in on a slot. The re-check closes
        the gap between reading `published` and counting in; the slot a thread holds is remembered per thread, so
        several instances on several threads never let go of each other's snapshot. */
    const Snapshot& acquire() { auto& h = heldSlot(); h = enter(); return slots[(size_t) h]; }
    void release() { auto& h = heldSlot(); if (h >= 0) { readers[(size_t) h].fetch_sub (1); h = -1; } }
    /** the UI's own claim on a snapshot (never the audio thread's flag) */
    const Snapshot& acquireUi() { auto& h = heldSlotUi(); h = enter(); return slots[(size_t) h]; }
    void releaseUi() { auto& h = heldSlotUi(); if (h >= 0) { readers[(size_t) h].fetch_sub (1); h = -1; } }
    uint64_t snapshotVersion() const { return version.load(); }

    // ---- star names (words the user wrote while a node was active) ----
    std::vector<std::pair<std::string, float>> starWords (int node, int maxWords = 2)
    {
        std::lock_guard<std::mutex> l (wordLock);
        std::vector<std::pair<std::string, float>> out;
        if (auto it = nodeWords.find (node); it != nodeWords.end())
        {
            for (auto& kv : it->second) out.push_back (kv);
            std::sort (out.begin(), out.end(), [] (auto& a, auto& b) { return a.second > b.second; });
            if ((int) out.size() > maxWords) out.resize ((size_t) maxWords);
        }
        return out;
    }
    void setNoteWords (std::vector<std::string> w) { std::lock_guard<std::mutex> l (wordLock); currentWords = std::move (w); }

    // ---- memories (snapshots on disk): each size has its own folder (medium: memories/, as before; small and large:
    // memories-small/, memories-large/). The list shows the current size's; a memory of another size never loads into
    // this one (the file says what size it is), it waits in its own folder for that size.
    struct Memory { std::string file, label; uint64_t steps = 0; int64_t time = 0; };
    std::vector<Memory> memories() const
    {
        std::vector<Memory> out;
        std::ifstream idx (fsPath (memoriesFolder() + "/index.txt"));
        std::string line;
        while (std::getline (idx, line))
        {
            Memory m; std::stringstream ss (line); std::string steps, t;
            if (std::getline (ss, m.file, '\t') && std::getline (ss, steps, '\t') && std::getline (ss, t, '\t'))
            {
                std::getline (ss, m.label);
                // a damaged line is skipped, never thrown (this runs on the UI thread)
                char* e1 = nullptr; char* e2 = nullptr;
                m.steps = std::strtoull (steps.c_str(), &e1, 10); m.time = std::strtoll (t.c_str(), &e2, 10);
                if (e1 != steps.c_str() && e2 != t.c_str()) out.push_back (m);
            }
        }
        return out;
    }
    /** save the current brain as a named memory */
    void remember (const std::string& label)
    {
        auto l = lockModel();
        const auto t = (int64_t) std::chrono::duration_cast<std::chrono::seconds> (std::chrono::system_clock::now().time_since_epoch()).count();
        const std::string name = "m" + std::to_string (t) + "_" + std::to_string (vaeSteps) + ".nsb";
        const std::string mdir = memoriesFolder();
        mkdirs (mdir);
        save (mdir + "/" + name);
        std::ofstream idx (fsPath (mdir + "/index.txt"), std::ios::app);
        std::string clean = label; for (auto& c : clean) if (c == '\t' || c == '\n') c = ' ';
        idx << name << '\t' << vaeSteps << '\t' << t << '\t' << clean << '\n';
    }
    /** go back to a memory (the shared brain becomes that state at the next sync) */
    bool recall (const std::string& file)
    {
        auto l = lockModel();
        if (! load (memoriesFolder() + "/" + file)) return false;
        forceOverwrite = true;
        publishNow = true;
        return true;
    }
    /** forget everything: fresh random weights (the brain file is overwritten at the next sync) */
    void reset()
    {
        auto l = lockModel();
        initModels ((uint32_t) std::chrono::steady_clock::now().time_since_epoch().count());
        forceOverwrite = true; publishNow = true;
    }
    void requestSync() { syncNow = true; cv.notify_all(); }
    const std::string& folder() const { return dir; }

    /** for tests: run the trainer loop body synchronously */
    void trainFor (int iterations) { for (int i = 0; i < iterations; ++i) iterate (true); publish (true); }
    /** for benchmarks: the trainer loop body as it runs live (no step forced), until nothing is left to do or maxIter;
        then (optionally) a publish. Returns the rounds that did work. */
    int trainPending (int maxIter, bool publishAfter = false)
    {
        int n = 0; while (n < maxIter && iterate (false)) ++n;
        if (publishAfter) publish (true);
        return n;
    }
    void publishForTests() { publish (true); }
    /** for benchmarks: n gradient steps as the trainer takes them (VAE every step, spatial / room every 2nd, GRU every
        4th), whatever is owed; false (none taken) until the replay holds 64 frames */
    bool trainSteps (int n)
    {
        std::lock_guard<std::mutex> lk (modelLock);
        if (replay.items.size() < 64) return false;
        for (int i = 0; i < n; ++i) trainStep();
        return true;
    }
    /** what the trainer itself holds, by part (parameters: trainable by gradient, + the reservoir's RLS readout) */
    struct Shape { size_t vae = 0, gru = 0, spatial = 0, room = 0, readout = 0, reservoirFixed = 0; int esnN = 0, gruH = 0; size_t trainable() const { return vae + gru + spatial + room + readout; } };
    Shape shape()
    {
        auto l = lockModel();
        Shape s; s.vae = vae.ps.count(); s.gru = gru.ps.count(); s.spatial = spatial.ps.count(); s.room = roomNet.ps.count();
        s.readout = esn.Wout.size(); s.reservoirFixed = esn.W.size() + esn.Win.size(); s.esnN = esn.N; s.gruH = gru.gru.H;
        return s;
    }
    // (1.3 slow dreamer) the slow dreamer's trainer: instances register a ring with slow.addFeeder(). Tests only: take
    // what was sent and train the slow dreamer alone (the VAE as it is)
    SlowTrainer slow;
    int trainSlowFor (int stepsN) { std::lock_guard<std::mutex> lk (modelLock); slow.drain (vae, featNorm, som); int n = 0; for (int i = 0; i < stepsN; ++i) n += slow.trainStep (vae, featNorm, som, std::max (0.25f, settings.plasticity.load()), rng) ? 1 : 0; return n; }
    /** asks the trainer to publish at its next round */
    void requestPublish() { publishNow = true; wake(); }
    /** tests only (HealthCheck): NaN into the trainer's weights, reservoir and map, as a numerical failure would */
    void debugPoison()
    {
        auto lk = lockModel();
        const float nan = std::numeric_limits<float>::quiet_NaN();
        Vec w; vae.ps.copyWeightsTo (w); if (! w.empty()) { w[w.size() / 2] = nan; vae.ps.setWeightsFrom (w); }
        if (! esn.Wout.empty()) esn.Wout[5] = nan;
        if (! som.w.empty()) som.w[17] = nan;
    }

    /** how much learning is still queued: frames waiting in the feeders + gradient steps owed (0 = caught up) */
    double backlog()
    {
        size_t pending = 0;
        { std::lock_guard<std::mutex> l (feedLock); for (auto& r : feeders) pending += r->empty() ? 0 : 1; }
        return (double) pending * 1000 + owedNow.load();
    }
    void wake() { cv.notify_one(); }

    // ---- offline training -------------------------------------------------------------------------------------
    /** progress / result of the last offline training run (read by the UI) */
    struct Offline
    {
        std::atomic<int> state { 0 };          // 0 idle, 1 analysing, 2 training, 3 done, 4 cancelled, 5 too little data
        std::atomic<int> epoch { 0 }, epochs { 0 }, bestEpoch { 0 }, trainFrames { 0 }, valFrames { 0 }, spatFrames { 0 };
        std::atomic<float> progress { 0 }, trainLoss { 0 }, valLoss { 0 }, bestVal { 0 }, spatVal { 0 };
        std::atomic<bool> cancel { false };
        float trainCurve[256] {}, valCurve[256] {};
    } offline;

    /** Batch training on a fixed dataset, as opposed to the online learning that runs while playing:
        - the frames are standardised with statistics of the whole set (two passes),
        - split into training / validation by contiguous 2 s blocks (every 10th block validates), so neighbouring,
          nearly identical frames never straddle the split,
        - shuffled minibatch epochs (VAE every batch, spatial net every 2nd, GRU every 4th on 25-frame windows that lie
          inside training blocks), learning rate decaying per epoch,
        - validation after each epoch; early stopping after `patience` epochs without improvement; the best weights
          (by validation loss) are restored at the end,
        - then the constellation (SOM) is refitted on the training latents and both sets join the replay / held-out
          memories, so live learning continues from here. */
    void trainOffline (const std::vector<std::vector<FeedItem>>& files, int maxEpochs, int patience = 5)
    {
        // the size cannot change while this runs (setArchitecture refuses): the best weights it keeps are this size's
        { std::lock_guard<std::mutex> lk (modelLock); offlineRunning = true; }
        struct ClearFlag { std::atomic<bool>& f; ~ClearFlag() { f = false; } } clearFlag { offlineRunning };
        const uint64_t epoch0 = archEpochN.load();
        offline.state = 2; offline.epoch = 0; offline.epochs = maxEpochs; offline.bestEpoch = 0; offline.progress = 0;
        { std::lock_guard<std::mutex> ll (lab.m); lab.line ("== offline training: %d file(s), up to %d epochs, patience %d (live learning paused)", (int) files.size(), maxEpochs, patience); }
        std::vector<Frame> train, val; std::vector<SeqChunk> trainSeq;
        {
            std::lock_guard<std::mutex> lk (modelLock);
            // pass 1: statistics
            for (auto& fl : files) for (auto& it : fl) if (it.learn)
            { featNorm.update (it.x); noiseNorm.update (it.noise); if (it.hasSpat) spatNorm.update (it.spat); }
            // pass 2: frames, split by block
            int block = 0;
            for (auto& fl : files)
            {
                std::vector<Frame> run;   // consecutive frames of this block (for sequences)
                for (size_t i = 0; i < fl.size(); ++i)
                {
                    if (i > 0 && i % 200 == 0) { if (block % 10 != 9) addSeqs (run, trainSeq); run.clear(); ++block; }
                    if (! fl[i].learn) { run.clear(); continue; }
                    const Frame f = makeFrame (fl[i]);
                    (block % 10 == 9 ? val : train).push_back (f);
                    run.push_back (f);
                }
                if (block % 10 != 9) addSeqs (run, trainSeq);
                ++block;
            }
            // too little to hold out a block: take the last tenth
            if (val.empty() && train.size() >= 50) { const size_t k = train.size() / 10; val.assign (train.end() - (long) k, train.end()); train.resize (train.size() - k); }
        }
        offline.trainFrames = (int) train.size(); offline.valFrames = (int) val.size();
        int ns = 0; for (auto& f : train) ns += f.hasSpat > 0; offline.spatFrames = ns;
        if (train.size() < 64 || val.empty()) { offline.state = 5; return; }
        { std::lock_guard<std::mutex> ll (lab.m); lab.line ("== split by 2 s blocks (every 10th held out): %d training frames, %d held-out frames, %d stereo, %d GRU sequences of 25 frames",
                                                            (int) train.size(), (int) val.size(), offline.spatFrames.load(), (int) trainSeq.size()); }

        std::vector<float> bestV, bestG, bestS; double best = 1e30; int bestEpoch = 0;
        std::vector<size_t> order (train.size()); std::iota (order.begin(), order.end(), 0);
        std::vector<size_t> spatIdx; for (size_t i = 0; i < train.size(); ++i) if (train[i].hasSpat > 0) spatIdx.push_back (i);
        const int batches = (int) (train.size() / 32);
        std::mt19937 orng (0x0ff1); // its own generator: the shared one belongs to the trainer thread (under modelLock)
        for (int ep = 0; ep < maxEpochs && ! offline.cancel; ++ep)
        {
            std::shuffle (order.begin(), order.end(), orng);
            const float lr = std::max (1e-4f, 1e-3f * std::pow (0.9f, (float) ep)) * std::clamp (settings.plasticity.load(), 0.25f, 4.0f);
            double sum = 0;
            for (int b = 0; b < batches && ! offline.cancel; ++b)
            {
                std::lock_guard<std::mutex> lk (modelLock);
                if (archEpochN.load() != epoch0) { offline.cancel = true; break; }
                std::vector<const Frame*> batch; for (int k = 0; k < 32; ++k) batch.push_back (&train[order[(size_t) (b * 32 + k)]]);
                vae.beta = std::min (settings.betaMax.load(), settings.betaMax.load() * (float) vaeSteps / 3000.0f);
                optV.lr = lr; vae.ps.zeroGrad();
                const bool deep = (vaeSteps + 1) % 10 == 0;
                if (deep) vae.ps.copyWeightsTo (labPrev);
                const auto t0 = std::chrono::steady_clock::now();
                const auto L = vae.trainBatch (batch, rng);
                const double gn = optV.step (vae.ps);
                const double us = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - t0).count();
                if (! vae.ps.finite() || ! std::isfinite (L.total)) { labRestore(); if (! good.empty()) vae.ps.setWeightsFrom (good); optV.reset (vae.ps); continue; }
                ++vaeSteps; stats.vaeSteps = vaeSteps; sum += L.recon;
                labObserve (L, gn, us, batch, 0, deep, true);
                if (vaeSteps % 25 == 0) labExample (val[(size_t) (rng() % val.size())]);
                stats.recon = (float) (stats.recon * 0.98 + 0.02 * L.recon); stats.kl = (float) (stats.kl * 0.98 + 0.02 * L.kl); stats.beta = vae.beta; stats.lr = lr;
                if (vaeSteps % 500 == 0) vae.ps.copyWeightsTo (good);
                if (b % 2 == 0 && spatIdx.size() >= 32)
                {
                    Vec zs, cs, ts;
                    for (int k = 0; k < 32; ++k)
                    {
                        const Frame& f = train[spatIdx[(size_t) (rng() % spatIdx.size())]];
                        float mu[kZ]; vae.encode (f.x.data(), f.cond.data(), mu);
                        zs.insert (zs.end(), mu, mu + kZ); cs.insert (cs.end(), f.cond.begin(), f.cond.end()); ts.insert (ts.end(), f.spat.begin(), f.spat.end());
                    }
                    optS.lr = lr; spatial.ps.zeroGrad(); const double nll = spatial.trainBatch (zs, cs, ts, 32); optS.step (spatial.ps);
                    if (spatial.ps.finite()) { ++spatSteps; stats.spatSteps = spatSteps; stats.spatNll = (float) (stats.spatNll * 0.97 + 0.03 * nll); }
                    else { spatial.init (91, arch); optS.reset (spatial.ps); stats.health.spatResets++; }
                }
                if (b % 4 == 0 && trainSeq.size() >= 8) trainGruOn (trainSeq, 0.5f * lr);
                offline.progress = ((float) ep + (float) (b + 1) / (float) batches) / (float) maxEpochs;
            }
            // validation
            double tr = 0, va = 0, sv = 0; int sn = 0;
            {
                std::lock_guard<std::mutex> lk (modelLock);
                const size_t nv = std::min<size_t> (val.size(), 4000), nt = std::min<size_t> (train.size(), 2000);
                for (size_t i = 0; i < nv; ++i) { const Frame& f = val[i * val.size() / nv]; va += evalRecon (f); if (f.hasSpat > 0 && spatSteps > 0) { sv += evalSpat (f); ++sn; } }
                for (size_t i = 0; i < nt; ++i) tr += evalRecon (train[i * train.size() / nt]);
                va /= (double) nv; tr /= (double) nt;
                if (va < best - 1e-5) { best = va; bestEpoch = ep + 1; vae.ps.copyWeightsTo (bestV); gru.ps.copyWeightsTo (bestG); spatial.ps.copyWeightsTo (bestS); }
            }
            (void) sum;
            offline.epoch = ep + 1; offline.trainLoss = (float) tr; offline.valLoss = (float) va; offline.bestVal = (float) best; offline.bestEpoch = bestEpoch;
            if (sn > 0) offline.spatVal = (float) (sv / sn);
            offline.trainCurve[ep % 256] = (float) tr; offline.valCurve[ep % 256] = (float) va;
            {
                std::lock_guard<std::mutex> ll (lab.m);
                lab.line ("== epoch %d/%d  %d batches x 32  lr %.2e  |  eval-mode mse  train %.5f  held-out %.5f  gap %+.5f  |  best %.5f @ epoch %d%s",
                          ep + 1, maxEpochs, batches, (double) lr, tr, va, va - tr, best, bestEpoch, bestEpoch == ep + 1 ? "  (new best: weights kept)" : "");
                if (ep + 1 - bestEpoch >= patience) lab.line ("== early stop: %d epochs without improvement on the held-out block; restoring the weights of epoch %d", patience, bestEpoch);
            }
            publish (true);
            if (ep + 1 - bestEpoch >= patience) break;   // early stopping
        }
        {
            std::lock_guard<std::mutex> lk (modelLock);
            if (archEpochN.load() != epoch0) { offline.state = 4; return; }
            if (! bestV.empty() && bestV.size() == vae.ps.count() && bestG.size() == gru.ps.count() && bestS.size() == spatial.ps.count())
                { vae.ps.setWeightsFrom (bestV); gru.ps.setWeightsFrom (bestG); spatial.ps.setWeightsFrom (bestS); }
            optV.reset (vae.ps); optG.reset (gru.ps); optS.reset (spatial.ps);
            vae.ps.copyWeightsTo (good);
            // the constellation, refitted on the training latents
            for (int pass = 0; pass < 3; ++pass)
                for (size_t i = 0; i < train.size(); i += 2) { float mu[kZ]; const Frame& f = train[(i * 7919 + (size_t) pass) % train.size()]; vae.encode (f.x.data(), f.cond.data(), mu); som.learn (mu); }
            // live learning continues from here: the data joins the replay and held-out memories
            for (auto& f : train) replay.add (f);
            for (auto& f : val) held.add (f);
            for (auto& c : trainSeq) seqs.add (c);
            stats.holdout = (int) held.items.size(); stats.replaySize = (int) replay.items.size();
            frames += train.size() + val.size(); stats.framesLearned = frames;
        }
        publish (true); syncNow = true; wake();
        offline.state = offline.cancel ? 4 : 3;
    }

private:
    Vec labPrev;   // the VAE's weights before a "deep" step (for the per-layer update ratio)
    std::chrono::steady_clock::time_point labLast = std::chrono::steady_clock::now();
    size_t vaeParamCount() { size_t n = 0; for (auto* q : vae.ps.list) n += q->size(); return n; }
    size_t gruParamCount() { size_t n = 0; for (auto* q : gru.ps.list) n += q->size(); return n; }

    static void layerStat (LayerStat& L, const Param& W, const Param& b, const float* prev, const Vec* act)
    {
        double ww = 0, gg = 0, dd = 0; float mx = 1e-9f;
        for (size_t i = 0; i < W.size(); ++i)
        {
            ww += (double) W.w[i] * W.w[i]; gg += (double) W.g[i] * W.g[i]; mx = std::max (mx, std::abs (W.w[i]));
            if (prev) { const double d = W.w[i] - prev[i]; dd += d * d; }
        }
        const double n = (double) std::max<size_t> (1, W.size());
        L.wRms = (float) std::sqrt (ww / n); L.gRms = (float) std::sqrt (gg / n); L.wMax = mx;
        L.upd = prev ? (float) std::sqrt (dd / std::max (1e-30, ww)) : L.upd;
        L.params = W.size() + b.size();
        L.wHist.fill (0); L.gHist.fill (0);
        for (size_t i = 0; i < W.size(); ++i)
        {
            const int k = std::clamp ((int) std::lround ((W.w[i] / mx * 0.5f + 0.5f) * 32), 0, 32); L.wHist[(size_t) k] += 1;
            const float lg = std::log10 (std::abs (W.g[i]) + 1e-12f);
            const int q = std::clamp ((int) std::lround ((lg + 9.0f) / 8.0f * 32), 0, 32); L.gHist[(size_t) q] += 1;
        }
        const float hm = *std::max_element (L.wHist.begin(), L.wHist.end()), gm = *std::max_element (L.gHist.begin(), L.gHist.end());
        for (auto& v : L.wHist) v /= std::max (1.0f, hm);
        for (auto& v : L.gHist) v /= std::max (1.0f, gm);
        if (act && ! act->empty())
        {
            double s = 0, s2 = 0; size_t neg = 0;
            for (float y : *act) { s += y; s2 += (double) y * y; neg += y < 0; }
            const double m = s / (double) act->size();
            L.actMean = (float) m; L.actStd = (float) std::sqrt (std::max (0.0, s2 / (double) act->size() - m * m)); L.negFrac = (float) neg / (float) act->size(); L.hasAct = true;
        }
    }

    /** after each VAE step: the losses, the optimiser, the latent per dimension, the error per output; every 10th
        step also the layers, the weight matrices and the batch's activations */
    void labObserve (const VAE::Losses& L, double gn, double us, const std::vector<const Frame*>& batch, int nRecent, bool deep, bool offlineMode)
    {
        std::lock_guard<std::mutex> lk (lab.m);
        const int B = (int) batch.size();
        Lab::Step s; s.total = (float) L.total; s.recon = (float) L.recon; s.harm = (float) L.harm; s.noise = (float) L.noise; s.kl = (float) L.kl;
        s.beta = vae.beta; s.lr = optV.lr; s.gnorm = (float) gn; s.clipK = gn > optV.clip ? (float) (optV.clip / gn) : 1.0f; s.us = (float) us;
        lab.series[(size_t) (lab.pos % Lab::N)] = s; lab.pos = (lab.pos + 1) % Lab::N; ++lab.count; lab.last = s;
        const auto now = std::chrono::steady_clock::now();
        const double dt = std::max (1e-6, std::chrono::duration<double> (now - labLast).count()); labLast = now;
        lab.stepsPerSec = (float) (0.95 * lab.stepsPerSec + 0.05 * std::min (20000.0, 1.0 / dt));
        int voiced = 0; for (auto* f : batch) voiced += f->voiced > 0.5f;
        lab.batchRecent = nRecent; lab.batchReplay = B - nRecent; lab.batchVoiced = voiced; lab.offlineMode = offlineMode;
        lab.adamT = optV.t; lab.adamClip = optV.clip; lab.adamWd = optV.wd;
        // the error per output, from this batch's forward pass
        const float* o = vae.dout.Y.data();
        if (vae.dout.Y.size() >= (size_t) B * kOut)
        {
            for (int i = 0; i < kFeat; ++i)
            { double e = 0; for (int r = 0; r < B; ++r) { const double d = o[(size_t) r * kOut + i] - batch[(size_t) r]->x[(size_t) i]; e += d * d; } lab.featErr[(size_t) i] = (float) (0.97 * lab.featErr[(size_t) i] + 0.03 * e / B); }
            for (int i = 0; i < kNoise; ++i)
            { double e = 0; for (int r = 0; r < B; ++r) { const double d = o[(size_t) r * kOut + kFeat + kHarm + i] - batch[(size_t) r]->noise[(size_t) i]; e += d * d; } lab.noiseErr[(size_t) i] = (float) (0.97 * lab.noiseErr[(size_t) i] + 0.03 * e / B); }
            std::array<double, kHarm> he {}; double vw = 0;
            for (int r = 0; r < B; ++r)
            {
                const float* h = o + (size_t) r * kOut + kFeat; float mx = -1e9f; for (int i = 0; i < kHarm; ++i) mx = std::max (mx, h[i]);
                double z = 0; float p[kHarm]; for (int i = 0; i < kHarm; ++i) { p[i] = std::exp (h[i] - mx); z += p[i]; }
                const float v = batch[(size_t) r]->voiced; vw += v;
                for (int i = 0; i < kHarm; ++i) he[(size_t) i] += v * std::abs (p[i] / z - batch[(size_t) r]->harm[(size_t) i]);
            }
            if (vw > 0.5) for (int i = 0; i < kHarm; ++i) lab.harmErr[(size_t) i] = (float) (0.97 * lab.harmErr[(size_t) i] + 0.03 * he[(size_t) i] / vw);
        }
        // the posterior per latent dimension
        if (vae.mu.size() >= (size_t) B * kZ)
            for (int j = 0; j < kZ; ++j)
            {
                double kl = 0, m = 0, m2 = 0, sg = 0;
                for (int r = 0; r < B; ++r)
                {
                    const float mu = vae.mu[(size_t) r * kZ + j], lv = vae.lv[(size_t) r * kZ + j];
                    kl += -0.5 * (1 + lv - mu * mu - std::exp (lv)); m += mu; m2 += (double) mu * mu; sg += std::exp (0.5 * lv);
                }
                m /= B;
                lab.klDim[(size_t) j] = (float) (0.95 * lab.klDim[(size_t) j] + 0.05 * kl / B);
                lab.muMean[(size_t) j] = (float) (0.95 * lab.muMean[(size_t) j] + 0.05 * m);
                lab.muStd[(size_t) j] = (float) (0.95 * lab.muStd[(size_t) j] + 0.05 * std::sqrt (std::max (0.0, m2 / B - m * m)));
                lab.sigMean[(size_t) j] = (float) (0.95 * lab.sigMean[(size_t) j] + 0.05 * sg / B);
            }
        lab.line ("%s#%06llu  B%d %dr/%dp %dv  L %.5f = rec %.5f + .25*harm %.4f + noise %.5f + %.3f*kl %.4f  |g| %.3f%s  lr %.2e  t%ld  %.0fus",
                  offlineMode ? "off " : "vae ", (unsigned long long) vaeSteps, B, nRecent, B - nRecent, voiced, L.total, L.recon, L.harm, L.noise, (double) vae.beta, L.kl,
                  gn, gn > optV.clip ? " (clipped)" : "", (double) optV.lr, optV.t, us);
        if (! deep) return;
        // ---- the layers
        struct Ly { Dense* d; const char* name; const char* act; };
        const Ly ly[] = { { &vae.e1, "enc.1", "lrelu" }, { &vae.fe.map, "film.enc", "affine" }, { &vae.e2, "enc.2", "lrelu" }, { &vae.eh, "enc.head", "mu|logvar" },
                          { &vae.d1, "dec.1", "lrelu" }, { &vae.fd.map, "film.dec", "affine" }, { &vae.d2, "dec.2", "lrelu" }, { &vae.dout, "dec.out", "x|harm|noise" } };
        if (lab.layers.size() < 11) lab.layers.resize (11);
        size_t off = 0;
        for (int k = 0; k < 8; ++k)
        {
            auto& st = lab.layers[(size_t) k]; st.name = ly[k].name; st.act = ly[k].act; st.in = ly[k].d->in; st.out = ly[k].d->out;
            const float* prev = labPrev.size() >= off + ly[k].d->W.size() ? labPrev.data() + off : nullptr;
            layerStat (st, ly[k].d->W, ly[k].d->b, prev, &ly[k].d->Y);
            off += ly[k].d->W.size() + ly[k].d->b.size();
        }
        lab.layersAt = vaeSteps;
        auto mat = [] (Lab::Mat& M, const char* name, const Param& W, int rows, int cols)
        {
            M.name = name; M.rows = rows; M.cols = cols; M.v.assign (W.w.begin(), W.w.end());
            double ss = 0; for (float x : M.v) ss += (double) x * x; M.scale = (float) std::sqrt (ss / std::max<size_t> (1, M.v.size()));
        };
        const std::string n0 = "enc.1  W  " + std::to_string (vae.e1.out) + " x " + std::to_string (vae.e1.in), n1 = "dec.2  W  " + std::to_string (vae.d2.out) + " x " + std::to_string (vae.d2.in),
                          n2 = "dec.out  W  " + std::to_string (vae.dout.out) + " x " + std::to_string (vae.dout.in);
        mat (lab.W[0], n0.c_str(), vae.e1.W, vae.e1.out, vae.e1.in); mat (lab.W[1], n1.c_str(), vae.d2.W, vae.d2.out, vae.d2.in); mat (lab.W[2], n2.c_str(), vae.dout.W, vae.dout.out, vae.dout.in);
        auto actm = [B] (Lab::Mat& M, const char* name, const Vec& Y, int units, bool expHalf = false)
        {
            M.name = name; M.rows = B; M.cols = units; M.v.assign (Y.begin(), Y.begin() + (long) std::min (Y.size(), (size_t) B * units));
            if (expHalf) for (auto& x : M.v) x = std::exp (0.5f * x);
            double s = 0, s2 = 0; for (float x : M.v) { s += x; s2 += (double) x * x; }
            const double m = s / std::max<size_t> (1, M.v.size()); M.scale = (float) std::max (1e-6, std::sqrt (std::max (0.0, s2 / std::max<size_t> (1, M.v.size()) - m * m)));
        };
        actm (lab.A[0], "enc.1", vae.e1.Y, vae.e1.out); actm (lab.A[1], "enc.2", vae.e2.Y, vae.e2.out); actm (lab.A[2], "mu", vae.mu, kZ); actm (lab.A[3], "sigma", vae.lv, kZ, true);
        actm (lab.A[4], "dec.1", vae.d1.Y, vae.d1.out); actm (lab.A[5], "dec.2", vae.d2.Y, vae.d2.out);
        double gsum = 0; for (int k = 0; k < 8; ++k) gsum += lab.layers[(size_t) k].upd;
        lab.line ("deep #%06llu  per-layer |dW|/|W|: enc.1 %.1e  enc.2 %.1e  head %.1e  dec.1 %.1e  dec.2 %.1e  out %.1e  |  lrelu negative: enc.1 %.0f%%  dec.2 %.0f%%",
                  (unsigned long long) vaeSteps, (double) lab.layers[0].upd, (double) lab.layers[2].upd, (double) lab.layers[3].upd, (double) lab.layers[4].upd, (double) lab.layers[6].upd,
                  (double) lab.layers[7].upd, 100.0 * lab.layers[0].negFrac, 100.0 * lab.layers[6].negFrac);
        (void) gsum;
    }
    void labGru (double nll, double gn)
    {
        std::lock_guard<std::mutex> lk (lab.m);
        lab.gruNll = (float) nll; lab.gruGnorm = (float) gn; ++lab.gruStepsSeen;
        lab.line ("gru #%06llu  bptt T=25 B=8  in z|c %d -> h %d -> mu|logvar %d  gaussian nll %.4f / dim  |g| %.3f  lr %.2e",
                  (unsigned long long) gruSteps, kZ + kCond, gru.gru.H, 2 * kZ, nll, gn, (double) optG.lr);
        if (lab.layers.size() < 11) lab.layers.resize (11);
        if (gruSteps % 5 == 0)
        {
            auto& a = lab.layers[8]; a.name = "gru.Wx"; a.act = "gates z,r,n"; a.in = kZ + kCond; a.out = 3 * gru.gru.H; layerStat (a, gru.gru.Wx, gru.gru.bx, nullptr, nullptr);
            auto& b = lab.layers[9]; b.name = "gru.Uh"; b.act = "recurrent"; b.in = gru.gru.H; b.out = 3 * gru.gru.H; layerStat (b, gru.gru.Uh, gru.gru.bh, nullptr, gru.gru.hs.empty() ? nullptr : &gru.gru.hs.back());
            auto& c = lab.layers[10]; c.name = "gru.head"; c.act = "mu|logvar"; c.in = gru.gru.H; c.out = 2 * kZ; layerStat (c, gru.head.W, gru.head.b, nullptr, &gru.head.Y);
        }
    }
    /** a held-out frame through the network in eval mode (the latent mean) */
    void labExample (const Frame& f)
    {
        float mu[kZ], lv[kZ], out[kOut];
        vae.encode (f.x.data(), f.cond.data(), mu, lv); vae.decode (mu, f.cond.data(), out);
        std::lock_guard<std::mutex> lk (lab.m);
        double e = 0;
        for (int i = 0; i < kFeat; ++i) { lab.exX[(size_t) i] = f.x[(size_t) i]; lab.exXh[(size_t) i] = out[i]; const double d = out[i] - f.x[(size_t) i]; e += d * d; }
        float mx = -1e9f; for (int i = 0; i < kHarm; ++i) mx = std::max (mx, out[kFeat + i]);
        double z = 0; for (int i = 0; i < kHarm; ++i) { lab.exHp[(size_t) i] = std::exp (out[kFeat + i] - mx); z += lab.exHp[(size_t) i]; }
        for (int i = 0; i < kHarm; ++i) { lab.exHp[(size_t) i] = (float) (lab.exHp[(size_t) i] / z); lab.exHt[(size_t) i] = f.harm[(size_t) i]; }
        for (int i = 0; i < kNoise; ++i) { lab.exNt[(size_t) i] = f.noise[(size_t) i]; lab.exNp[(size_t) i] = out[kFeat + kHarm + i]; }
        for (int j = 0; j < kZ; ++j) { lab.exMu[(size_t) j] = mu[j]; lab.exSig[(size_t) j] = std::exp (0.5f * lv[j]); }
        lab.exErr = (float) (e / kFeat); lab.exVoiced = f.voiced; lab.exValid = true; lab.exAt = vaeSteps;
        lab.line ("held #%06llu  a held-out frame (never trained on) through enc -> mu -> dec:  feature mse %.5f  voiced %.2f  |mu| %.2f",
                  (unsigned long long) vaeSteps, e / kFeat, (double) f.voiced, [&] { double a = 0; for (float x : mu) a += (double) x * x; return std::sqrt (a); }());
    }
    /** non-finite SOM nodes: each takes its finite neighbours' mean (or a small random point) */
    void repairSom()
    {
        int fixed = 0;
        for (int n = 0; n < kSom * kSom; ++n)
        {
            float* wn = som.w.data() + (size_t) n * kZ; bool ok = true; for (int j = 0; j < kZ; ++j) ok = ok && std::isfinite (wn[j]);
            if (ok) continue;
            const int r = n / kSom, c = n % kSom; float acc[kZ] {}; int cnt = 0;
            for (int dr = -1; dr <= 1; ++dr) for (int dc = -1; dc <= 1; ++dc)
            {
                const int rr = r + dr, cc = c + dc; if ((dr == 0 && dc == 0) || rr < 0 || cc < 0 || rr >= kSom || cc >= kSom) continue;
                const float* o = som.w.data() + ((size_t) rr * kSom + cc) * kZ; bool ok2 = true; for (int j = 0; j < kZ; ++j) ok2 = ok2 && std::isfinite (o[j]);
                if (ok2) { for (int j = 0; j < kZ; ++j) acc[j] += o[j]; ++cnt; }
            }
            std::normal_distribution<float> nd;
            for (int j = 0; j < kZ; ++j) wn[j] = cnt > 0 ? acc[j] / cnt : 0.1f * nd (rng);
            ++fixed;
        }
        for (auto& h : som.hits) if (! std::isfinite (h)) h = 0;
        if (fixed > 0)
        {
            stats.health.somRepairs++;
            std::lock_guard<std::mutex> ll (lab.m); lab.line ("!!   %d SOM nodes were non-finite: rebuilt from their neighbours", fixed);
        }
    }
    void labRestore()
    {
        stats.health.vaeRestores++;
        std::lock_guard<std::mutex> lk (lab.m); ++lab.restores;
        lab.line ("!!   non-finite loss or weights at step %llu: weights restored from the last good copy, Adam moments reset", (unsigned long long) vaeSteps);
    }

    struct SeqChunk { std::array<std::array<float, kFeat>, 25> x; std::array<float, kCond> cond; };

    /** Eval-mode losses (latent mean, no sampling, unweighted feature MSE) on training vs held-out frames; the
        active units of the latent; the spatial network's held-out NLL and the coverage of its ±1σ interval. */
    void evaluate()
    {
        if (held.items.size() < 32 || replay.items.size() < 32) return;
        auto recon = [&] (const Frame& f)
        {
            float mu[kZ], out[kOut]; vae.encode (f.x.data(), f.cond.data(), mu); vae.decode (mu, f.cond.data(), out);
            double e = 0; for (int i = 0; i < kFeat; ++i) { const double d = out[i] - f.x[(size_t) i]; e += d * d; }
            return e / kFeat;
        };
        const size_t n = std::min<size_t> (128, held.items.size());
        double tr = 0, va = 0;
        double m1[kZ] {}, m2[kZ] {};
        double snll = 0, cover = 0; int sn = 0;
        for (size_t i = 0; i < n; ++i)
        {
            tr += recon (replay.sample());
            const Frame& h = held.items[(i * 7919) % held.items.size()];
            va += recon (h);
            float mu[kZ]; vae.encode (h.x.data(), h.cond.data(), mu);
            for (int j = 0; j < kZ; ++j) { m1[j] += mu[j]; m2[j] += (double) mu[j] * mu[j]; }
            if (h.hasSpat > 0 && spatSteps > 0)
            {
                float m[kSpatial], lv[kSpatial]; spatial.infer (mu, h.cond.data(), m, lv);
                for (int j = 0; j < kSpatial; ++j)
                {
                    const double e = h.spat[(size_t) j] - m[j], v = std::exp ((double) lv[j]);
                    snll += 0.5 * (std::log (2 * M_PI * v) + e * e / v); cover += std::abs (e) <= std::sqrt (v) ? 1 : 0;
                }
                ++sn;
            }
        }
        stats.trainRecon = (float) (tr / n); stats.valRecon = (float) (va / n);
        int active = 0;
        for (int j = 0; j < kZ; ++j) { const double v = m2[j] / n - (m1[j] / n) * (m1[j] / n); stats.unitVar[(size_t) j] = (float) v; active += v > 0.01 ? 1 : 0; }
        stats.activeUnits = active;
        if (sn > 0) { stats.spatValNll = (float) (snll / (sn * kSpatial)); stats.spatCoverage = (float) (cover / (sn * kSpatial)); }
        {
            std::lock_guard<std::mutex> ll (lab.m);
            lab.line ("eval @%llu  eval-mode (latent mean) mse over %d frames:  train %.5f  held-out %.5f  gap %+.5f  |  active units %d/%d (Cov_x E_q[z] > 0.01)%s",
                      (unsigned long long) vaeSteps, (int) n, tr / n, va / n, (va - tr) / n, active, kZ,
                      sn > 0 ? "" : "");
            if (sn > 0) lab.line ("eval @%llu  spatial net: held-out gaussian nll %.3f / dim, ±1σ coverage %.0f%% (68%% if calibrated)", (unsigned long long) vaeSteps, snll / (sn * kSpatial), 100.0 * cover / (sn * kSpatial));
        }
        const int ep = stats.evalPos.load(); stats.evTrainHist[ep % 128] = stats.trainRecon; stats.evValHist[ep % 128] = stats.valRecon; stats.evalPos = ep + 1;
    }

    void initModels (uint32_t seed)
    {
        vae.init (seed, arch); gru.init (seed + 1, arch); esn.init (seed + 2, archSpec (arch).esnN); som.init (seed + 3); spatial.init (seed + 4, arch);
        featNorm.init (kFeat); noiseNorm.init (kNoise); spatNorm.init (kSpatial); roomNorm.init (kRoom); roomNet.init (seed + 5, arch); optR = {}; optR.lr = 1e-3f; roomSteps = 0; stats.roomSteps = 0; stats.roomFrames = 0;
        optV = {}; optG = {}; optG.lr = 5e-4f; optS = {}; optS.lr = 1e-3f; spatSteps = 0;
        replay.init (20000); seqs.init (400); held.init (512); heldCount = 0;
        vaeSteps = gruSteps = frames = 0;
        esnState.assign ((size_t) esn.N, 0.0f); std::fill (prevMu, prevMu + kZ, 0.0f);
        {
            std::lock_guard<std::mutex> l (wordLock); nodeWords.clear();
        }
        good.clear();
        baseValid = false;
        slow.init (seed + 6);   // (1.3 slow dreamer)
    }

    void run()
    {
        auto lastPublish = std::chrono::steady_clock::now(), lastSync = lastPublish, lastSize = lastPublish;
        while (running)
        {
            if (lockWanted.load() > 0) { std::this_thread::sleep_for (std::chrono::microseconds (200)); continue; }   // (someone waits for the model)
            const bool worked = iterate (false);
            const auto now = std::chrono::steady_clock::now();
            if (publishNow || now - lastPublish > std::chrono::milliseconds (100)) { publish (false); lastPublish = now; publishNow = false; }
            if (syncNow || now - lastSync > std::chrono::seconds (30)) { sync(); lastSync = now; syncNow = false; }
            // another process (or another brain object on this folder) changed the size: follow it
            if (now - lastSize > std::chrono::milliseconds (500)) { lastSize = now; followSharedSize(); }
            if (! worked)
            {
                std::unique_lock<std::mutex> l (sleepLock);
                cv.wait_for (l, std::chrono::milliseconds (settings.intensive ? 1 : 8));
            }
        }
    }

    /** one round: take new frames, learn from them, take gradient steps. Returns true if it did work. */
    bool iterate (bool test)
    {
        std::lock_guard<std::mutex> lk (modelLock);
        int got = 0;
        {
            std::lock_guard<std::mutex> l (feedLock);
            FeedItem it;
            // (someone else waits for the model — a size switch, a save, the UI: stop taking frames, they wait in the ring)
            for (auto& r : feeders)
                for (int n = 0; n < 256 && lockWanted.load (std::memory_order_relaxed) == 0 && r->pop (it); ++n) { take (it); ++got; }
        }
        if (! settings.frozen.load()) got += slow.drain (vae, featNorm, som) > 0 ? 1 : 0;   // (1.3 slow dreamer)
        const bool frozen = settings.frozen.load() || settings.plasticity.load() <= 0.0f;
        if (frozen || replay.items.size() < 64) return got > 0;

        // how many gradient steps are owed: ~1 per 2 new frames live, continuous when files are fed, a slow trickle
        // of consolidation from replay when idle ("sleep")
        owed += got * 0.5;
        const bool idle = got == 0;
        stats.sleeping = idle && ! settings.intensive;
        if (settings.intensive) owed = std::max (owed, 4.0);
        else if (idle) owed += 0.12 * settings.sleepRate.load();
        if (test) owed = std::max (owed, 1.0);
        int steps = 0;
        while (owed >= 1.0 && steps < 8 && lockWanted.load (std::memory_order_relaxed) == 0) { trainStep(); owed -= 1.0; ++steps; }
        owedNow = settings.intensive ? 0.0 : owed;
        return got > 0 || steps > 0;
    }

    /** a standardised training frame from a feed item (statistics as they are now) */
    Frame makeFrame (const FeedItem& it) const
    {
        Frame f;
        featNorm.apply (it.x, f.x.data());
        std::copy (it.harm, it.harm + kHarm, f.harm.begin());
        noiseNorm.apply (it.noise, f.noise.data());
        std::copy (it.cond, it.cond + kCond, f.cond.begin());
        f.voiced = it.voiced;
        if (it.hasSpat) { spatNorm.apply (it.spat, f.spat.data()); for (auto& v : f.spat) v = std::clamp (v, -6.0f, 6.0f); f.hasSpat = 1; }
        if (it.hasRoom) { roomNorm.apply (it.room, f.room.data()); for (auto& v : f.room) v = std::clamp (v, -6.0f, 6.0f); f.hasRoom = 1; }
        for (auto& v : f.x) v = std::clamp (v, -6.0f, 6.0f);
        for (auto& v : f.noise) v = std::clamp (v, -6.0f, 6.0f);
        return f;
    }
    /** 25-frame windows (stride 12) of a run of consecutive frames, for the GRU */
    static void addSeqs (const std::vector<Frame>& run, std::vector<SeqChunk>& out)
    {
        for (size_t s = 0; s + 25 <= run.size(); s += 12)
        { SeqChunk c; for (int t = 0; t < 25; ++t) c.x[(size_t) t] = run[s + (size_t) t].x; c.cond = run[s].cond; out.push_back (c); }
    }
    void trainGruOn (const std::vector<SeqChunk>& pool, float lr)
    {
        std::vector<std::vector<std::array<float, kZ>>> seqZ (8, std::vector<std::array<float, kZ>> (25));
        std::vector<std::array<float, kCond>> cond (8);
        for (int b = 0; b < 8; ++b)
        {
            const auto& c = pool[(size_t) (rng() % pool.size())];
            cond[(size_t) b] = c.cond;
            for (int t = 0; t < 25; ++t) vae.encode (c.x[(size_t) t].data(), c.cond.data(), seqZ[(size_t) b][(size_t) t].data());
        }
        optG.lr = lr; gru.ps.zeroGrad();
        const double nll = gru.trainBatch (seqZ, cond);
        const double gn = optG.step (gru.ps);
        if (gru.ps.finite()) { ++gruSteps; stats.gruSteps = gruSteps; stats.gruNll = (float) (stats.gruNll * 0.95 + 0.05 * nll); labGru (nll, gn); }
        else { gru.init (77, arch); optG.reset (gru.ps); stats.health.gruResets++; }
    }
    /** eval mode: latent mean, no sampling, unweighted feature MSE */
    double evalRecon (const Frame& f) const
    {
        float mu[kZ], out[kOut]; vae.encode (f.x.data(), f.cond.data(), mu); vae.decode (mu, f.cond.data(), out);
        double e = 0; for (int i = 0; i < kFeat; ++i) { const double d = out[i] - f.x[(size_t) i]; e += d * d; }
        return e / kFeat;
    }
    /** Gaussian NLL per dimension of the spatial features (standardised units) */
    double evalSpat (const Frame& f) const
    {
        float mu[kZ], m[kSpatial], lv[kSpatial]; vae.encode (f.x.data(), f.cond.data(), mu); spatial.infer (mu, f.cond.data(), m, lv);
        double s = 0; for (int j = 0; j < kSpatial; ++j) { const double e = f.spat[(size_t) j] - m[j], v = std::exp ((double) lv[j]); s += 0.5 * (std::log (2 * M_PI * v) + e * e / v); }
        return s / kSpatial;
    }

    static bool finiteItem (const FeedItem& it)
    {
        auto ok = [] (const float* v, int n) { for (int i = 0; i < n; ++i) if (! std::isfinite (v[i])) return false; return true; };
        return ok (it.x, kFeat) && ok (it.harm, kHarm) && ok (it.noise, kNoise) && ok (it.cond, kCond) && std::isfinite (it.voiced)
            && (! it.hasSpat || ok (it.spat, kSpatial)) && (! it.hasRoom || ok (it.room, kRoom));
    }
    static bool finiteVec (const Vec& v) { for (float x : v) if (! std::isfinite (x)) return false; return true; }
    /** a statistic that went non-finite starts again (the model's inputs would all be NaN otherwise) */
    void repairNorm (RunningNorm& n, int dim)
    {
        if (finiteVec (n.mean) && finiteVec (n.var)) return;
        n.init (dim); stats.health.normRepairs++;
        std::lock_guard<std::mutex> ll (lab.m); lab.line ("!!   a running normaliser went non-finite: started again");
    }
    void take (const FeedItem& it)
    {
        stats.framesSeen++;
        stats.health.lastFrameMs = Stats::nowMs();
        if (! finiteItem (it)) { stats.health.rejectedFrames++; return; }
        if (! it.learn || settings.frozen) return;
        featNorm.update (it.x); noiseNorm.update (it.noise);
        Frame f;
        featNorm.apply (it.x, f.x.data());
        std::copy (it.harm, it.harm + kHarm, f.harm.begin());
        noiseNorm.apply (it.noise, f.noise.data());
        std::copy (it.cond, it.cond + kCond, f.cond.begin());
        f.voiced = it.voiced;
        if (it.hasSpat)
        {
            spatNorm.update (it.spat); spatNorm.apply (it.spat, f.spat.data());
            for (auto& v : f.spat) v = std::clamp (v, -6.0f, 6.0f);
            f.hasSpat = 1; stats.spatFrames++;
        }
        if (it.hasRoom)
        {
            roomNorm.update (it.room); roomNorm.apply (it.room, f.room.data());
            for (auto& v : f.room) v = std::clamp (v, -6.0f, 6.0f);
            f.hasRoom = 1; stats.roomFrames++;
        }
        for (auto& v : f.x) v = std::clamp (v, -6.0f, 6.0f);
        for (auto& v : f.noise) v = std::clamp (v, -6.0f, 6.0f);
        // every 10th frame goes to the held-out set instead of the training sets (the live latent stream below still
        // sees it: the SOM and the reservoir are unsupervised and online)
        if (++heldCount % 10 == 0) { held.add (f); stats.holdout = (int) held.items.size(); }
        else
        {
            replay.add (f);
            recent[(size_t) (recentPos++ % recent.size())] = f;
        }
        // sequences for the GRU: 25 consecutive frames
        chunk.x[(size_t) chunkFill] = f.x; chunk.cond = f.cond;
        if (++chunkFill == 25) { seqs.add (chunk); chunkFill = 0; }
        // the live latent stream: SOM, ESN, star words
        float mu[kZ]; vae.encode (f.x.data(), f.cond.data(), mu);
        bool muOk = true; for (int j = 0; j < kZ; ++j) muOk = muOk && std::isfinite (mu[j]);
        if (! muOk)
        {
            // the encoder or the statistics went bad: repair what can be repaired, learn nothing more from this frame
            repairNorm (featNorm, kFeat); repairNorm (noiseNorm, kNoise);
            if (! vae.ps.finite()) { if (! good.empty()) vae.ps.setWeightsFrom (good); if (! vae.ps.finite()) vae.init (1234, arch); optV.reset (vae.ps); stats.health.vaeRestores++; }
            return;
        }
        const int b = som.learn (mu);
        {   // the SOM node just moved: check it (cheap); the whole map every 1000 frames
            bool ok = true; const float* wn = som.w.data() + (size_t) b * kZ; for (int j = 0; j < kZ; ++j) ok = ok && std::isfinite (wn[j]);
            if (! ok || (frames % 1000 == 0 && ! finiteVec (som.w))) repairSom();
        }
        stats.lastBmu = b;
        float in[EchoState::I]; std::copy (prevMu, prevMu + kZ, in); std::copy (f.cond.begin(), f.cond.end(), in + kZ);
        esn.advance (esnState.data(), in);
        float pred[kZ]; esn.readout (esnState.data(), pred);
        double e = 0; for (int j = 0; j < kZ; ++j) e += (pred[j] - mu[j]) * (pred[j] - mu[j]);
        stats.esnErr = (float) (0.99 * stats.esnErr + 0.01 * e / kZ);
        stats.surprise = (float) std::min (1.0, std::sqrt (e / kZ) / 1.5);
        for (float& v : esnState) if (! std::isfinite (v)) { std::fill (esnState.begin(), esnState.end(), 0.0f); break; }
        if (! esn.learn (esnState.data(), mu))
        {
            stats.health.esnResets++;
            std::fill (esnState.begin(), esnState.end(), 0.0f);
            std::lock_guard<std::mutex> ll (lab.m); lab.line ("!!   the reservoir's readout went non-finite: started again (the VAE, GRU and SOM are untouched)");
        }
        if (! std::isfinite (stats.surprise.load())) stats.surprise = 0;
        if (! std::isfinite (stats.esnErr.load())) stats.esnErr = 0;
        std::copy (mu, mu + kZ, prevMu);
        {
            std::lock_guard<std::mutex> l (wordLock);
            for (auto& w : currentWords)
            {
                auto& m = nodeWords[b];
                m[w] += 1.0f;
                if (m.size() > 12)   // keep the strongest
                {
                    auto weakest = std::min_element (m.begin(), m.end(), [] (auto& a, auto& c) { return a.second < c.second; });
                    m.erase (weakest);
                }
            }
        }
        ++frames;
        stats.framesLearned = frames;
        if (frames % 100 == 0)
        {
            std::lock_guard<std::mutex> ll (lab.m);
            lab.line ("in   +100 frames (%llu learned)  replay %d / held-out %d  |  som bmu %03x σ %.2f η %.3f  |  esn rls err %.4f  surprise %.0f%%  |  f0 feat %+.2f  loud %+.2f (standardised)",
                      (unsigned long long) frames, (int) replay.items.size(), (int) held.items.size(), b, som.sigma(), som.eta(), (double) stats.esnErr.load(), 100.0 * stats.surprise.load(),
                      (double) f.x[(size_t) kF0], (double) f.x[(size_t) kLoud]);
        }
        stats.esnUpdates = esn.updates;
        stats.replaySize = (int) replay.items.size();
    }

    void trainStep()
    {
        const float p = std::clamp (settings.plasticity.load(), 0.0f, 4.0f);
        // learning rate: warm start 1e-3, decaying to a floor of 2e-4 (never zero: plasticity), scaled by the user
        const float base = std::max (2e-4f, 1e-3f * std::exp (-(float) vaeSteps / 60000.0f));
        optV.lr = base * p; optG.lr = 0.5f * base * p;
        vae.beta = std::min (settings.betaMax.load(), settings.betaMax.load() * (float) vaeSteps / 3000.0f);
        // batch: half recent, half replay
        std::vector<const Frame*> batch;
        const size_t have = std::min<size_t> (recentPos, recent.size());
        for (int i = 0; i < 32; ++i)
            batch.push_back (i < 16 && have > 0 ? &recent[(size_t) (rng() % have)] : &replay.sample());
        const bool deep = (vaeSteps + 1) % 10 == 0;
        if (deep) vae.ps.copyWeightsTo (labPrev);
        vae.ps.zeroGrad();
        const auto t0 = std::chrono::steady_clock::now();
        const auto L = vae.trainBatch (batch, rng);
        const double gnV = optV.step (vae.ps);
        const double usV = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - t0).count();
        if (! vae.ps.finite() || ! std::isfinite (L.total))
        {
            labRestore();
            if (! good.empty()) vae.ps.setWeightsFrom (good);
            optV.reset (vae.ps);
            return;
        }
        ++vaeSteps;
        stats.vaeSteps = vaeSteps;
        stats.health.lastStepMs = Stats::nowMs(); stats.health.trainerUs = (int) usV;
        labObserve (L, gnV, usV, batch, have > 0 ? 16 : 0, deep, false);
        if (vaeSteps % 25 == 0 && (held.items.size() > 0 || replay.items.size() > 0)) labExample (held.items.empty() ? replay.sample() : held.sample());
        stats.recon = (float) (stats.recon * 0.98 + 0.02 * L.recon);
        stats.kl = (float) (stats.kl * 0.98 + 0.02 * L.kl);
        stats.harm = (float) (stats.harm * 0.98 + 0.02 * L.harm);
        stats.beta = vae.beta; stats.lr = optV.lr;
        if (vaeSteps % 500 == 0) vae.ps.copyWeightsTo (good);
        if (vaeSteps % 200 == 0) evaluate();
        if (vaeSteps % 40 == 0)
        {
            const int hp = stats.histPos.load();
            stats.reconHist[hp % Stats::kHist] = stats.recon; stats.gruHist[hp % Stats::kHist] = stats.gruNll;
            stats.histPos = hp + 1;
        }
        // spatial network on replayed stereo frames, every 2nd step (latents from the current encoder, detached)
        if (vaeSteps % 2 == 0 && stats.spatFrames.load() > 64)
        {
            Vec zs, cs, ts; int B = 0;
            for (int tries = 0; tries < 160 && B < 32; ++tries)
            {
                const Frame& f = (tries % 2 == 0 && have > 0) ? recent[(size_t) (rng() % have)] : replay.sample();
                if (f.hasSpat <= 0) continue;
                float mu[kZ]; vae.encode (f.x.data(), f.cond.data(), mu);
                zs.insert (zs.end(), mu, mu + kZ); cs.insert (cs.end(), f.cond.begin(), f.cond.end()); ts.insert (ts.end(), f.spat.begin(), f.spat.end());
                ++B;
            }
            if (B >= 8)
            {
                optS.lr = 1e-3f * p;
                spatial.ps.zeroGrad();
                const double nll = spatial.trainBatch (zs, cs, ts, B);
                const double gnS = optS.step (spatial.ps);
                if (spatial.ps.finite())
                {
                    ++spatSteps; stats.spatSteps = spatSteps; stats.spatNll = (float) (stats.spatNll * 0.97 + 0.03 * nll);
                    std::lock_guard<std::mutex> ll (lab.m); lab.spatNll = (float) nll; lab.spatGnorm = (float) gnS;
                    if (spatSteps % 10 == 0) lab.line ("spat #%06llu  B%d stereo frames, z detached  β-nll %.4f  |g| %.3f  lr %.2e", (unsigned long long) spatSteps, B, nll, gnS, (double) optS.lr);
                }
                else { spatial.init (91, arch); optS.reset (spatial.ps); stats.health.spatResets++; }
            }
        }
        // room network on replayed frames, every 2nd step (what room the input was in, from the same latent)
        if (vaeSteps % 2 == 1 && stats.roomFrames.load() > 64)
        {
            Vec zs, cs, ts; int B = 0;
            for (int tries = 0; tries < 160 && B < 32; ++tries)
            {
                const Frame& f = (tries % 2 == 0 && have > 0) ? recent[(size_t) (rng() % have)] : replay.sample();
                if (f.hasRoom <= 0) continue;
                float mu[kZ]; vae.encode (f.x.data(), f.cond.data(), mu);
                zs.insert (zs.end(), mu, mu + kZ); cs.insert (cs.end(), f.cond.begin(), f.cond.end()); ts.insert (ts.end(), f.room.begin(), f.room.end());
                ++B;
            }
            if (B >= 8)
            {
                optR.lr = 1e-3f * p;
                roomNet.ps.zeroGrad();
                const double nll = roomNet.trainBatch (zs, cs, ts, B);
                const double gnR = optR.step (roomNet.ps);
                if (roomNet.ps.finite())
                {
                    ++roomSteps; stats.roomSteps = roomSteps; stats.roomNll = (float) (stats.roomNll * 0.97 + 0.03 * nll);
                    std::lock_guard<std::mutex> ll (lab.m);
                    if (roomSteps % 10 == 0) lab.line ("room #%06llu  B%d frames, z detached  β-nll %.4f  |g| %.3f", (unsigned long long) roomSteps, B, nll, gnR);
                }
                else { roomNet.init (93, arch); optR.reset (roomNet.ps); stats.health.roomResets++; }
            }
        }
        // GRU on replayed sequences, every 4th step
        if (vaeSteps % 4 == 0 && seqs.items.size() >= 8)
        {
            std::vector<std::vector<std::array<float, kZ>>> seqZ (8, std::vector<std::array<float, kZ>> (25));
            std::vector<std::array<float, kCond>> cond (8);
            for (int b = 0; b < 8; ++b)
            {
                const auto& c = seqs.sample();
                cond[(size_t) b] = c.cond;
                for (int t = 0; t < 25; ++t) vae.encode (c.x[(size_t) t].data(), c.cond.data(), seqZ[(size_t) b][(size_t) t].data());
            }
            gru.ps.zeroGrad();
            const double nll = gru.trainBatch (seqZ, cond);
            const double gnG = optG.step (gru.ps);
            if (gru.ps.finite()) { ++gruSteps; stats.gruSteps = gruSteps; stats.gruNll = (float) (stats.gruNll * 0.95 + 0.05 * nll); labGru (nll, gnG); }
            else { gru.init (77, arch); optG.reset (gru.ps); stats.health.gruResets++; }
        }
        // (1.3 slow dreamer) every 8th step: one step of the slow dreamer (8 windows of 25 beats; bounded cost)
        if (vaeSteps % 8 == 0 && slow.trainStep (vae, featNorm, som, p, rng) && slow.steps % 50 == 0)
        { std::lock_guard<std::mutex> ll (lab.m); lab.line ("slow #%06llu  gru over beat summaries T=24 B=8  nll %.4f / dim  |  next-region skill vs repeat-last: train %+.0f%%  held-out %+.0f%% (%d windows)",
              (unsigned long long) slow.steps.load(), (double) slow.nll.load(), 100.0 * slow.trainSkill.load(), 100.0 * slow.heldSkill.load(), slow.heldN.load()); }
    }

    int enter()
    {
        for (;;)
        {
            const int i = published.load();
            readers[(size_t) i].fetch_add (1);
            if (published.load() == i) return i;
            readers[(size_t) i].fetch_sub (1);
        }
    }
    static int& heldSlot()   { static thread_local int h = -1; return h; }
    static int& heldSlotUi() { static thread_local int h = -1; return h; }

    void publish (bool force)
    {
        std::lock_guard<std::mutex> pl (publishLock);   // one publisher at a time (trainer thread, offline training)
        // never write the slot a reader holds: `force` waits a little for it to be let go
        const int target = 1 - published.load();
        for (int k = 0; readers[(size_t) target].load() > 0; ++k)
        {
            if (! force || k > 400) return;
            std::this_thread::sleep_for (std::chrono::microseconds (500));
        }
        auto lk = lockModel();
        // only a model that is all finite reaches the audio threads (otherwise the last good one stays there)
        const bool valid = modelFinite();
        stats.health.modelValid = valid;
        if (! valid) { stats.health.publishSkips++; recoverModel(); return; }
        Snapshot& s = slots[(size_t) target];
        copyInto (s);
        stats.health.lastPublishMs = Stats::nowMs();
        {
            const uint64_t params = (uint64_t) (vae.ps.count() + gru.ps.count() + spatial.ps.count() + roomNet.ps.count());
            stats.health.modelBytes = params * sizeof (float) * 4                                     // weights, gradients, Adam m and v
                + (uint64_t) (replay.items.capacity() + held.items.capacity() + recent.size()) * sizeof (Frame)
                + (uint64_t) seqs.items.capacity() * sizeof (SeqChunk)
                + (uint64_t) (esn.W.size() + esn.Win.size() + esn.Wout.size() + som.w.size()) * sizeof (float) + (uint64_t) esn.Pd.size() * sizeof (double)
                + 2 * sizeof (Snapshot) + params * sizeof (float) * 2                                  // the two published copies
                + (uint64_t) slow.bytes();                                                              // (1.3 slow dreamer)
        }
        published.store (target);
        version++;
        {
            std::lock_guard<std::mutex> ll (lab.m); ++lab.publishes;
            if (lab.publishes % 50 == 1) lab.line ("pub  snapshot v%llu -> audio threads (double-buffered, lock-free): vae %d params, gru %d, step %llu",
                                                   (unsigned long long) version.load(), (int) vaeParamCount(), (int) gruParamCount(), (unsigned long long) vaeSteps);
        }
    }
    bool modelFinite() const
    {
        return vae.ps.finite() && gru.ps.finite() && esn.finite() && finiteVec (som.w) && finiteVec (featNorm.mean) && finiteVec (featNorm.var)
            && finiteVec (noiseNorm.mean) && finiteVec (noiseNorm.var) && spatial.ps.finite() && roomNet.ps.finite()
            && slow.finite();   // (1.3 slow dreamer)
    }
    /** put every part that went non-finite back to a working state (called with the model lock held) */
    void recoverModel()
    {
        if (! vae.ps.finite()) { if (! good.empty()) vae.ps.setWeightsFrom (good); if (! vae.ps.finite()) vae.init (1234, arch); optV.reset (vae.ps); stats.health.vaeRestores++; }
        if (! gru.ps.finite()) { gru.init (77, arch); optG.reset (gru.ps); stats.health.gruResets++; }
        if (! esn.finite()) { esn.reset(); stats.health.esnResets++; }
        if (! finiteVec (som.w)) repairSom();
        repairNorm (featNorm, kFeat); repairNorm (noiseNorm, kNoise); repairNorm (spatNorm, kSpatial); repairNorm (roomNorm, kRoom);
        if (! spatial.ps.finite()) { spatial.init (91, arch); optS.reset (spatial.ps); stats.health.spatResets++; }
        if (! roomNet.ps.finite()) { roomNet.init (93, arch); optR.reset (roomNet.ps); stats.health.roomResets++; }
        if (! slow.finite()) slow.repair (95);   // (1.3 slow dreamer)
        std::lock_guard<std::mutex> ll (lab.m); lab.line ("!!   the model had non-finite parts: repaired; the audio kept the last good snapshot meanwhile");
    }
    void copyInto (Snapshot& s)
    {
        s.vae = vae; s.gru = gru; s.esn.Win = esn.Win; s.esn.W = esn.W; s.esn.Wout = esn.Wout; s.esn.leak = esn.leak;
        s.som = som; s.feat = featNorm; s.noise = noiseNorm; s.steps = vaeSteps; s.frames = frames;
        s.spatial = spatial; s.spat = spatNorm; s.spatSteps = spatSteps;
        for (Dense* d : { &s.spatial.h1, &s.spatial.h2, &s.spatial.out }) { d->X.clear(); d->Y.clear(); }
        s.spatial.ps = {};
        s.room = roomNet; s.roomN = roomNorm; s.roomSteps = roomSteps;
        for (Dense* d : { &s.room.h1, &s.room.h2, &s.room.out }) { d->X.clear(); d->Y.clear(); }
        s.room.ps = {};
        // drop training caches from the copy (inference uses infer()/step())
        for (Dense* d : { &s.vae.e1, &s.vae.e2, &s.vae.eh, &s.vae.d1, &s.vae.d2, &s.vae.dout, &s.vae.fe.map, &s.vae.fd.map, &s.gru.head })
            { d->X.clear(); d->Y.clear(); }
        s.vae.fe.Hin.clear(); s.vae.fe.GB.clear(); s.vae.fd.Hin.clear(); s.vae.fd.GB.clear();
        for (auto* v : { &s.gru.gru.xs, &s.gru.gru.hs, &s.gru.gru.zs, &s.gru.gru.rs, &s.gru.gru.ns, &s.gru.gru.uhn }) v->clear();
        s.vae.ps = {}; s.gru.ps = {};
        s.esn.N = esn.N; s.arch = arch; s.archEpoch = archEpochN.load();
        slow.publish (s.slow);   // (1.3 slow dreamer)
    }

    // ---- persistence ------------------------------------------------------------------------------------------
    struct Blob { Vec vae, gru, wout, esnW, esnWin, som, hits, fm, fv, nm, nv, spat, sm, sv, room, rm, rv; double fc = 0, nc = 0, sc = 0, rc = 0; uint64_t steps = 0, gsteps = 0, frames = 0, ssteps = 0, rsteps = 0; bool hasRoom = false;
                   Vec slowW; uint64_t slowSteps = 0; bool hasSlow = false; };   // (1.3 slow dreamer: an optional trailer)
    void toBlob (Blob& b)
    {
        vae.ps.copyWeightsTo (b.vae); gru.ps.copyWeightsTo (b.gru);
        b.wout = esn.Wout; b.esnW = esn.W; b.esnWin = esn.Win; b.som = som.w; b.hits = som.hits;
        b.fm = featNorm.mean; b.fv = featNorm.var; b.nm = noiseNorm.mean; b.nv = noiseNorm.var;
        b.fc = featNorm.count; b.nc = noiseNorm.count; b.steps = vaeSteps; b.gsteps = gruSteps; b.frames = frames;
        spatial.ps.copyWeightsTo (b.spat); b.sm = spatNorm.mean; b.sv = spatNorm.var; b.sc = spatNorm.count; b.ssteps = spatSteps;
        roomNet.ps.copyWeightsTo (b.room); b.rm = roomNorm.mean; b.rv = roomNorm.var; b.rc = roomNorm.count; b.rsteps = roomSteps; b.hasRoom = true;
        // (1.3 slow dreamer) only once it has learned something: an untrained slow dreamer writes no trailer, so a brain
        // from before it (or one only read) is written back byte for byte (ArchCheck)
        if (slow.steps > 0) { slow.weightsTo (b.slowW); b.slowSteps = slow.steps; b.hasSlow = true; } else b.hasSlow = false;
    }
    void fromBlob (const Blob& b)
    {
        vae.ps.setWeightsFrom (b.vae); gru.ps.setWeightsFrom (b.gru);
        esn.Wout = b.wout; esn.W = b.esnW; esn.Win = b.esnWin; som.w = b.som; som.hits = b.hits;
        som.steps = b.frames;
        featNorm.mean = b.fm; featNorm.var = b.fv; noiseNorm.mean = b.nm; noiseNorm.var = b.nv;
        featNorm.count = b.fc; noiseNorm.count = b.nc; vaeSteps = b.steps; gruSteps = b.gsteps; frames = b.frames;
        spatial.ps.setWeightsFrom (b.spat); spatNorm.mean = b.sm; spatNorm.var = b.sv; spatNorm.count = b.sc; spatSteps = b.ssteps; stats.spatSteps = spatSteps;
        if (b.hasRoom) { roomNet.ps.setWeightsFrom (b.room); roomNorm.mean = b.rm; roomNorm.var = b.rv; roomNorm.count = b.rc; roomSteps = b.rsteps; stats.roomSteps = roomSteps; }
        stats.vaeSteps = vaeSteps; stats.gruSteps = gruSteps; stats.framesLearned = frames;
        if (b.hasSlow) slow.weightsFrom (b.slowW, b.slowSteps);   // (1.3 slow dreamer; a file without it keeps the slow dreamer as it is)
    }
    static void putVec (std::ostream& o, const Vec& v) { const uint64_t n = v.size(); o.write ((const char*) &n, 8); o.write ((const char*) v.data(), (std::streamsize) (n * 4)); }
    static bool getVec (std::istream& i, Vec& v, size_t expect)
    {
        uint64_t n = 0; i.read ((char*) &n, 8);
        if (! i || n != expect) return false;
        v.resize (n); i.read ((char*) v.data(), (std::streamsize) (n * 4)); return (bool) i;
    }
    /** the network's shape, in the file's header (for a medium brain: the value 1.3 wrote, so its files still match) */
    uint32_t archHash() const { return (uint32_t) (kFeat * 131 + kZ * 7 + kCond * 3 + gru.gru.H + kSom * 1000 + esn.N * 17 + (int) vae.ps.count() + (int) gru.ps.count() + (int) spatial.ps.count() * 3 + kSpatial); }
    bool writeBlob (const std::string& path, const Blob& b)
    {
        const std::string tmp = path + ".tmp";
        {
            std::ofstream o (fsPath (tmp), std::ios::binary);
            if (! o) return false;
            // medium: version 2, the 1.3 layout byte for byte (older peers read it); the others: version 3 + the size
            const uint32_t h[3] = { kMagic, arch == Arch::Medium ? kVersionMedium : kVersion, archHash() };
            o.write ((const char*) h, sizeof (h));
            if (arch != Arch::Medium) { const uint32_t id = (uint32_t) arch; o.write ((const char*) &id, 4); }
            o.write ((const char*) &b.steps, 8); o.write ((const char*) &b.gsteps, 8); o.write ((const char*) &b.frames, 8);
            o.write ((const char*) &b.fc, 8); o.write ((const char*) &b.nc, 8);
            for (const Vec* v : { &b.vae, &b.gru, &b.wout, &b.esnW, &b.esnWin, &b.som, &b.hits, &b.fm, &b.fv, &b.nm, &b.nv }) putVec (o, *v);
            o.write ((const char*) &b.sc, 8); o.write ((const char*) &b.ssteps, 8);
            for (const Vec* v : { &b.spat, &b.sm, &b.sv }) putVec (o, *v);
            // the room network: an optional trailer (older files end before it; older builds stop reading before it)
            if (b.hasRoom)
            {
                const uint32_t tag = kRoomTag; o.write ((const char*) &tag, 4);
                o.write ((const char*) &b.rc, 8); o.write ((const char*) &b.rsteps, 8);
                for (const Vec* v : { &b.room, &b.rm, &b.rv }) putVec (o, *v);
            }
            // (1.3 slow dreamer) a second optional trailer: older builds stop reading before it
            if (b.hasSlow && b.hasRoom && b.slowW.size() == slow.paramCount())
            { const uint32_t tag[2] = { kSlowTag, 1u /* the trailer's own version */ }; o.write ((const char*) tag, 8); o.write ((const char*) &b.slowSteps, 8); putVec (o, b.slowW); }
            o.flush();
            if (! o) return false;
        }
        // replaces the old file in one step (std::rename can't replace an existing file on Windows)
        std::error_code ec; std::filesystem::rename (fsPath (tmp), fsPath (path), ec);
        return ! ec;
    }
    bool readBlob (const std::string& path, Blob& b)
    {
        std::ifstream i (fsPath (path), std::ios::binary);
        if (! i) return false;
        uint32_t h[3] {}; i.read ((char*) h, sizeof (h));
        if (! i || h[0] != kMagic || h[2] != archHash()) return false;
        // the file's size must be this brain's: a version-2 file is medium; version 3 says which (never reinterpreted)
        if (h[1] == kVersionMedium) { if (arch != Arch::Medium) return false; }
        else if (h[1] == kVersion) { uint32_t id = 0; i.read ((char*) &id, 4); if (! i || id != (uint32_t) arch) return false; }
        else return false;
        i.read ((char*) &b.steps, 8); i.read ((char*) &b.gsteps, 8); i.read ((char*) &b.frames, 8);
        i.read ((char*) &b.fc, 8); i.read ((char*) &b.nc, 8);
        return getVec (i, b.vae, vae.ps.count()) && getVec (i, b.gru, gru.ps.count()) && getVec (i, b.wout, esn.Wout.size())
            && getVec (i, b.esnW, esn.W.size()) && getVec (i, b.esnWin, esn.Win.size()) && getVec (i, b.som, som.w.size())
            && getVec (i, b.hits, som.hits.size()) && getVec (i, b.fm, (size_t) kFeat) && getVec (i, b.fv, (size_t) kFeat)
            && getVec (i, b.nm, (size_t) kNoise) && getVec (i, b.nv, (size_t) kNoise)
            && (i.read ((char*) &b.sc, 8), i.read ((char*) &b.ssteps, 8), (bool) i)
            && getVec (i, b.spat, spatial.ps.count()) && getVec (i, b.sm, (size_t) kSpatial) && getVec (i, b.sv, (size_t) kSpatial)
            && readRoomTrailer (i, b)
            && readSlowTrailer (i, b);   // (1.3 slow dreamer)
    }
    static constexpr uint32_t kRoomTag = 0x4d4f4f52;   // "ROOM"
    /** the optional room trailer: absent (an older file) is fine; present must be whole */
    bool readRoomTrailer (std::istream& i, Blob& b)
    {
        b.hasRoom = false;
        uint32_t tag = 0; i.read ((char*) &tag, 4);
        if (! i || tag != kRoomTag) { i.clear(); if (tag != 0) i.seekg (-4, std::ios::cur); return true; }   // ((1.3 slow dreamer) another trailer: read it next)
        i.read ((char*) &b.rc, 8); i.read ((char*) &b.rsteps, 8);
        if (! i) return true;
        Blob t; if (! (getVec (i, t.room, roomNet.ps.count()) && getVec (i, t.rm, (size_t) kRoom) && getVec (i, t.rv, (size_t) kRoom))) return true;   // (a damaged trailer: keep the rest)
        b.room = t.room; b.rm = t.rm; b.rv = t.rv; b.hasRoom = true;
        return true;
    }
    // (1.3 slow dreamer) the slow dreamer's optional trailer: absent (an older file) is fine; a damaged one is ignored
    static constexpr uint32_t kSlowTag = 0x574f4c53;   // "SLOW"
    bool readSlowTrailer (std::istream& i, Blob& b)
    {
        b.hasSlow = false;
        uint32_t tag = 0; i.read ((char*) &tag, 4);
        if (! i || tag != kSlowTag) { i.clear(); return true; }
        uint32_t ver = 0; i.read ((char*) &ver, 4); if (! i || ver != 1u) { i.clear(); return true; }   // (a later layout: left alone)
        uint64_t st = 0; i.read ((char*) &st, 8); if (! i) { i.clear(); return true; }
        Vec w; if (! getVec (i, w, slow.paramCount())) { i.clear(); return true; }
        b.slowW = std::move (w); b.slowSteps = st; b.hasSlow = true;
        return true;
    }
    bool load (const std::string& path)
    {
        Blob b;
        if (! readBlob (path, b)) return false;
        if (! blobFinite (b))
        {
            // a damaged brain is never loaded and never overwritten: kept beside it, and the network starts fresh
            const std::string kept = setAside (path, "damaged");
            stats.health.loadDamaged = true;
            std::lock_guard<std::mutex> ll (lab.m); lab.line ("!!   %s had non-finite weights: kept as %s, starting fresh", std::filesystem::path (path).filename().string().c_str(), kept.c_str());
            return false;
        }
        fromBlob (b);
        base = b; baseValid = true;
        vae.ps.copyWeightsTo (good);
        return true;
    }
    void save (const std::string& path) { Blob b; toBlob (b); if (blobFinite (b)) writeBlob (path, b); }
    static bool blobFinite (const Blob& b)
    {
        for (const Vec* v : { &b.vae, &b.gru, &b.wout, &b.esnW, &b.esnWin, &b.som, &b.hits, &b.fm, &b.fv, &b.nm, &b.nv, &b.spat, &b.sm, &b.sv, &b.room, &b.rm, &b.rv, &b.slowW /* (1.3 slow dreamer) */ })
            if (! finiteVec (*v)) return false;
        return true;
    }
    static void mkdirs (const std::string& p)
    {
        std::error_code ec; std::filesystem::create_directories (fsPath (p), ec);
    }
    /** a file that must not be loaded and must not be overwritten, renamed beside itself: brain-damaged-<time>.nsb for
        the medium brain (as 1.3 named it), brain-<size>-damaged-<time>.nsb, brain-unreadable-<time>.nsb ... */
    std::string setAside (const std::string& path, const char* why) const
    {
        std::error_code ec; const auto from = fsPath (path);
        const std::string st = from.stem().string(), stem = st.rfind ("brain-", 0) == 0 ? st : std::string ("brain");
        auto to = from; to.replace_filename (stem + "-" + why + "-" + std::to_string ((long long) std::time (nullptr)) + ".nsb");
        for (int k = 1; std::filesystem::exists (to, ec) && k < 100; ++k)
            to.replace_filename (stem + "-" + why + "-" + std::to_string ((long long) std::time (nullptr)) + "-" + std::to_string (k) + ".nsb");
        std::filesystem::rename (from, to, ec);
        return to.filename().string();
    }

public:
    /** Federated sync with this size's brain file: merged = file + (mine - base). Holds an exclusive file lock. Only
        brains of the same size ever merge: each size has its own file, and a file of another size is never read as
        this one (readBlob checks the size). */
    void sync()
    {
        auto lk = lockModel();
        syncLocked();
    }

private:
    void syncLocked()
    {
        mkdirs (dir);
        const std::string path = dir + "/" + brainFileName (arch);
        FileLock lock (dir + "/" + lockFileName (arch));
        if (! lock.ok()) return;
        Blob mine; toBlob (mine);
        if (! blobFinite (mine)) { stats.health.syncSkips++; recoverModel(); return; }
        Blob file;
        const bool readable = readBlob (path, file);
        // a file there that is not this brain (another size, a newer format, cut short) is never overwritten: set aside
        if (! readable) { std::error_code ec; if (std::filesystem::exists (fsPath (path), ec) && std::filesystem::file_size (fsPath (path), ec) > 0)
                            { const std::string kept = setAside (path, "unreadable"); std::lock_guard<std::mutex> ll (lab.m); lab.line ("!!   %s is not a %s brain this build can read: kept as %s", brainFileName (arch).c_str(), archName (arch), kept.c_str()); } }
        const bool haveFile = ! forceOverwrite && readable;
        // (the base is this size's: after a switch it is the loaded file, or nothing)
        const bool baseOk = baseValid && base.vae.size() == mine.vae.size() && base.gru.size() == mine.gru.size() && base.wout.size() == mine.wout.size()
                            && base.som.size() == mine.som.size() && base.spat.size() == mine.spat.size();
        if (haveFile && baseOk)
        {
            auto merge = [] (Vec& f, const Vec& m, const Vec& b) { for (size_t i = 0; i < f.size(); ++i) f[i] += m[i] - b[i]; };
            merge (file.vae, mine.vae, base.vae); merge (file.gru, mine.gru, base.gru); merge (file.wout, mine.wout, base.wout);
            merge (file.som, mine.som, base.som); merge (file.hits, mine.hits, base.hits); merge (file.spat, mine.spat, base.spat);
            // statistics: count-weighted
            auto wavg = [] (Vec& f, double fc, const Vec& m, double mc, const Vec& b, double bc)
            {
                const double add = std::max (0.0, mc - bc);
                for (size_t i = 0; i < f.size(); ++i) f[i] = (float) ((f[i] * fc + (m[i] * mc - b[i] * bc)) / std::max (1.0, fc + add));
                (void) mc;
            };
            const double addF = std::max (0.0, mine.fc - base.fc), addN = std::max (0.0, mine.nc - base.nc);
            if (addF > 0) { wavg (file.fm, file.fc, mine.fm, mine.fc, base.fm, base.fc); wavg (file.fv, file.fc, mine.fv, mine.fc, base.fv, base.fc); }
            if (addN > 0) { wavg (file.nm, file.nc, mine.nm, mine.nc, base.nm, base.nc); wavg (file.nv, file.nc, mine.nv, mine.nc, base.nv, base.nc); }
            file.fc += addF; file.nc += addN;
            { const double addS = std::max (0.0, mine.sc - base.sc);
              if (addS > 0) { wavg (file.sm, file.sc, mine.sm, mine.sc, base.sm, base.sc); wavg (file.sv, file.sc, mine.sv, mine.sc, base.sv, base.sc); }
              file.sc += addS; file.ssteps += mine.ssteps - std::min (mine.ssteps, base.ssteps); }
            if (file.hasRoom && mine.hasRoom && base.hasRoom && file.room.size() == mine.room.size() && base.room.size() == mine.room.size())
            {
                merge (file.room, mine.room, base.room);
                const double addR = std::max (0.0, mine.rc - base.rc);
                if (addR > 0) { wavg (file.rm, file.rc, mine.rm, mine.rc, base.rm, base.rc); wavg (file.rv, file.rc, mine.rv, mine.rc, base.rv, base.rc); }
                file.rc += addR; file.rsteps += mine.rsteps - std::min (mine.rsteps, base.rsteps);
            }
            else if (mine.hasRoom && ! file.hasRoom) { file.room = mine.room; file.rm = mine.rm; file.rv = mine.rv; file.rc = mine.rc; file.rsteps = mine.rsteps; file.hasRoom = true; }
            // (1.3 slow dreamer) merged like the others; a file without it takes this process's
            if (file.hasSlow && mine.hasSlow && base.hasSlow && file.slowW.size() == mine.slowW.size() && base.slowW.size() == mine.slowW.size())
            { merge (file.slowW, mine.slowW, base.slowW); file.slowSteps += mine.slowSteps - std::min (mine.slowSteps, base.slowSteps); }
            else if (mine.hasSlow && ! file.hasSlow) { file.slowW = mine.slowW; file.slowSteps = mine.slowSteps; file.hasSlow = true; }
            file.steps += mine.steps - std::min (mine.steps, base.steps);
            file.gsteps += mine.gsteps - std::min (mine.gsteps, base.gsteps);
            file.frames += mine.frames - std::min (mine.frames, base.frames);
            bool ok = true;
            for (auto* v : { &file.vae, &file.gru, &file.wout, &file.som }) for (float x : *v) if (! std::isfinite (x)) { ok = false; break; }
            if (ok)
            {
                fromBlob (file);
                writeBlob (path, file);
                base = file;
                stats.merges++;
            }
        }
        else
        {
            writeBlob (path, mine);
            base = mine;
        }
        stats.health.lastSyncMs = Stats::nowMs();
        baseValid = true; forceOverwrite = false;
    }

    /** the switch itself (switchLock held by the caller): returns false while offline training runs */
    bool switchTo (Arch a)
    {
        const auto t0 = std::chrono::steady_clock::now();
        auto lk = lockModel();
        const auto t1 = std::chrono::steady_clock::now();
        if (offlineRunning.load()) return false;
        if (a == arch) return true;
        const Arch from = arch;
        syncLocked();                       // this size's brain, saved (and merged) in its own file: nothing is lost
        arch = a; archNow = (int) a; archEpochN++;
        initModels (1234);                  // the new size's networks (the same seeds every process uses)
        recentPos = 0; chunkFill = 0; owed = 0; owedNow = 0;
        stats.resetLearning();
        const bool loaded = load (dir + "/" + brainFileName (a));
        if (! loaded) syncLocked();         // a new brain: on disk at once, so another process switching too starts from it
        if (const int d = debugSwitchDelayMs.load()) { debugInSwitchHold = true; std::this_thread::sleep_for (std::chrono::milliseconds (d)); debugInSwitchHold = false; }
        publishNow = true;
        lastSwitchWaitMs = std::chrono::duration<float, std::milli> (t1 - t0).count();
        lastSwitchMs = std::chrono::duration<float, std::milli> (std::chrono::steady_clock::now() - t0).count();
        {
            std::lock_guard<std::mutex> ll (lab.m);
            lab.layers.clear(); lab.layersAt = 0; for (auto& m : lab.W) m.v.clear(); for (auto& m : lab.A) m.v.clear(); lab.exValid = false;
            lab.line ("== brain size %s -> %s: the %s brain was saved to %s; %s (%llu steps)", archName (from), archName (a), archName (from),
                      brainFileName (from).c_str(), loaded ? ("loaded " + brainFileName (a)).c_str() : ("a new brain, written to " + brainFileName (a)).c_str(),
                      (unsigned long long) vaeSteps);
        }
        return true;
    }
    /** the trainer thread, twice a second: the folder's setting changed (another process switched): follow it */
    void followSharedSize()
    {
        std::unique_lock<std::mutex> sw (switchLock, std::try_to_lock);
        if (! sw.owns_lock()) return;
        const Arch want = readArchSetting (dir);
        if (want == architecture() || offlineRunning.load()) return;
        if (switchTo (want)) { sw.unlock(); publish (true); }
    }

    std::string dir;
    Arch arch = Arch::Medium;                       // the size (trainer side; written under modelLock)
    std::atomic<int> archNow { (int) Arch::Medium }; // the same, for any thread
    std::atomic<uint64_t> archEpochN { 0 };         // size switches so far
    std::atomic<bool> offlineRunning { false };
    std::atomic<int> lockWanted { 0 };
    std::mutex switchLock;
    // trainer-owned models
    VAE vae; LatentGRU gru; EchoState esn; SOM som;
    RunningNorm featNorm, noiseNorm, spatNorm;
    SpatialNet spatial; uint64_t spatSteps = 0;
    RoomNet roomNet; uint64_t roomSteps = 0; RunningNorm roomNorm;
    Adam optV, optG, optS, optR;
    Reservoir<Frame> replay, held; uint64_t heldCount = 0;
    Reservoir<SeqChunk> seqs;
    std::array<Frame, 512> recent {}; size_t recentPos = 0;
    SeqChunk chunk {}; int chunkFill = 0;
    std::vector<float> esnState; float prevMu[kZ] {};
    uint64_t vaeSteps = 0, gruSteps = 0, frames = 0;
    double owed = 0; std::atomic<double> owedNow { 0 };
    Vec good;
    Blob base; bool baseValid = false, forceOverwrite = false;
    std::mt19937 rng { 42 };
    // words → stars
    std::mutex wordLock;
    std::map<int, std::map<std::string, float>> nodeWords;
    std::vector<std::string> currentWords;
    // threads
    std::mutex modelLock, feedLock, sleepLock, publishLock;
    std::array<std::atomic<int>, 2> readers {};
    std::vector<std::shared_ptr<Ring>> feeders;
    std::condition_variable cv;
    std::thread worker;
    std::atomic<bool> running { false }, publishNow { false }, syncNow { false };
    // double-buffered snapshot
    std::array<Snapshot, 2> slots;
    std::atomic<int> published { 0 }, inUse { -1 }, uiInUse { -1 };
    std::atomic<uint64_t> version { 0 };
};
} // namespace ns::ml
