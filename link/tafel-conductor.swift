// tafel-conductor: play several Kindles running Neurosonde from the Mac, and stream one stereo input to all of them.
//
// Finds the tablets on WiFi by their beacon (UDP 47801), controls them with the Remote protocol (UDP 47802,
// src/com/femi/tafel/Remote.java) and streams audio to each one over the Mac link (TCP 47800, same protocol as
// tafel-link). Loose timing: each tablet keeps a ~250 ms WiFi jitter buffer; they are not sample-locked.
//
// Build: link/make-conductor.sh  (-> link/Tafel Conductor.app; or swiftc -O link/tafel-conductor.swift -o link/tafel-conductor)
import AppKit
import AudioToolbox
import CoreAudio
import Foundation

setvbuf(stdout, nil, _IOLBF, 0)
let started = Date()
let debugNet = ProcessInfo.processInfo.environment["TAFEL_DEBUG"] != nil
func log(_ s: String) { print(String(format: "%5.1f s  ", Date().timeIntervalSince(started)) + s) }
signal(SIGPIPE, SIG_IGN)
let linkPort: UInt16 = 47800, beaconPort: UInt16 = 47801, remotePort: UInt16 = 47802
let rate: Double = 44100
let NEURO = 9
let ENGINES = ["harmonic", "modal", "fm", "pulsar", "swarm", "scanned", "bowed", "shortwave", "ear tones"]

// ---------------------------------------------------------------- look (Neurosonde's: black, white, grey hairlines)
let BG = NSColor.black
let EDGE = NSColor(white: 0.16, alpha: 1)
let TEXT = NSColor(white: 0.93, alpha: 1)
let TEXT2 = NSColor(white: 0.6, alpha: 1)
let MUTED = NSColor(white: 0.35, alpha: 1)
let SEL = NSColor(white: 0.12, alpha: 1)
func mono(_ s: CGFloat) -> NSFont { NSFont.monospacedSystemFont(ofSize: s, weight: .regular) }
func put(_ s: String, _ p: NSPoint, _ size: CGFloat = 11, _ c: NSColor = TEXT) {
    (s as NSString).draw(at: p, withAttributes: [.font: mono(size), .foregroundColor: c])
}
func textWidth(_ s: String, _ size: CGFloat = 11) -> CGFloat { (s as NSString).size(withAttributes: [.font: mono(size)]).width }

class Flipped: NSView { override var isFlipped: Bool { true } }

/// rectangular text button; option-click (or a held click) runs `alt` when given (keep a memory / snapshot)
final class IkButton: Flipped {
    var title: String { didSet { needsDisplay = true } }
    var selected = false { didSet { needsDisplay = true } }
    var dim = false { didSet { needsDisplay = true } }
    var action: () -> Void
    var alt: (() -> Void)?
    var down = false
    var holdTimer: Timer?
    var held = false
    init(_ t: String, _ a: @escaping () -> Void) { title = t; action = a; super.init(frame: .zero) }
    required init?(coder: NSCoder) { fatalError() }
    override func draw(_ r: NSRect) {
        (selected || down ? SEL : BG).setFill(); bounds.fill()
        (selected ? TEXT : EDGE).setStroke()
        let p = NSBezierPath(rect: bounds.insetBy(dx: 0.5, dy: 0.5)); p.lineWidth = 1; p.stroke()
        let w = textWidth(title)
        put(title, NSPoint(x: (bounds.width - w) / 2, y: (bounds.height - 14) / 2), 11, dim ? MUTED : (selected ? TEXT : TEXT2))
    }
    override func mouseDown(with e: NSEvent) {
        down = true; held = false; needsDisplay = true
        if alt != nil {
            holdTimer = Timer.scheduledTimer(withTimeInterval: 0.6, repeats: false) { [weak self] _ in
                guard let s = self else { return }
                s.held = true; s.alt?(); s.flash()
            }
        }
    }
    override func mouseUp(with e: NSEvent) {
        holdTimer?.invalidate(); down = false; needsDisplay = true
        if held { return }
        if e.modifierFlags.contains(.option), let a = alt { a(); flash() } else { action() }
    }
    func flash() { selected = true; DispatchQueue.main.asyncAfter(deadline: .now() + 0.25) { self.selected = false } }
}

/// one parameter: label, a thin bar, the value. Drag (or scroll) to set; double-click = default; bool = click toggles.
final class IkFader: Flipped {
    var spec: PSpec
    var value: Double { didSet { needsDisplay = true } }
    var onChange: (Double) -> Void = { _ in }
    var touched = Date.distantPast
    var dragX: CGFloat = 0, dragN: Double = 0
    init(_ s: PSpec) { spec = s; value = s.value; super.init(frame: .zero) }
    required init?(coder: NSCoder) { fatalError() }
    var norm: Double { spec.toNorm(value) }
    override func draw(_ r: NSRect) {
        BG.setFill(); bounds.fill()
        let lw = bounds.width * 0.45
        var lab = spec.label
        while lab.count > 3 && textWidth(lab, 10.5) > lw - 8 { lab = String(lab.dropLast(lab.hasSuffix("…") ? 2 : 1)) + "…" }
        put(lab, NSPoint(x: 0, y: 3), 10.5, TEXT2)
        let bar = NSRect(x: lw, y: bounds.height / 2 - 4, width: bounds.width - lw - 62, height: 8)
        EDGE.setStroke(); NSBezierPath(rect: bar.insetBy(dx: 0.5, dy: 0.5)).stroke()
        TEXT.setFill()
        if spec.curve == 3 { if value > 0.5 { bar.insetBy(dx: 2, dy: 2).fill() } }
        else { NSRect(x: bar.minX, y: bar.minY, width: bar.width * CGFloat(norm), height: bar.height).fill() }
        put(spec.format(value), NSPoint(x: bar.maxX + 6, y: 3), 10.5, TEXT)
    }
    override func mouseDown(with e: NSEvent) {
        touched = Date()
        if e.clickCount == 2 { set(spec.def); return }
        if spec.curve == 3 { set(value > 0.5 ? 0 : 1); return }
        let p = convert(e.locationInWindow, from: nil)
        let lw = bounds.width * 0.45, bw = bounds.width - lw - 62
        if p.x >= lw && p.x <= lw + bw { set(spec.fromNorm(Double((p.x - lw) / bw))) }
        dragX = p.x; dragN = norm
    }
    override func mouseDragged(with e: NSEvent) {
        if spec.curve == 3 { return }
        touched = Date()
        let p = convert(e.locationInWindow, from: nil)
        let bw = bounds.width - bounds.width * 0.45 - 62
        let fine: Double = e.modifierFlags.contains(.shift) ? 0.1 : 1
        set(spec.fromNorm(max(0, min(1, dragN + Double((p.x - dragX) / bw) * fine))))
    }
    override func scrollWheel(with e: NSEvent) {
        if spec.curve == 3 { return }
        touched = Date()
        let step = spec.curve == 2 ? (e.scrollingDeltaY > 0 ? 1.0 : -1.0) / max(1, spec.max - spec.min) : Double(e.scrollingDeltaY) * 0.004
        if step != 0 { set(spec.fromNorm(max(0, min(1, norm + step)))) }
    }
    func set(_ v: Double) {
        let c = spec.clamp(v)
        if c == value { return }
        value = c; onChange(c)
    }
}

/// level bar
final class Meter: Flipped {
    var level: Double = 0 { didSet { needsDisplay = true } }
    override func draw(_ r: NSRect) {
        BG.setFill(); bounds.fill()
        EDGE.setStroke(); NSBezierPath(rect: bounds.insetBy(dx: 0.5, dy: 0.5)).stroke()
        // dB scale: -60..0
        let db = level > 0 ? 20 * log10(level) : -60
        let n = max(0, min(1, (db + 60) / 60))
        (db > -1 ? NSColor.white : TEXT2).setFill()
        NSRect(x: 1, y: 1, width: (bounds.width - 2) * CGFloat(n), height: bounds.height - 2).fill()
    }
}

final class Label: Flipped {
    var text = "" { didSet { if text != oldValue { needsDisplay = true } } }
    var size: CGFloat = 11, color = TEXT
    convenience init(_ t: String, _ s: CGFloat = 11, _ c: NSColor = TEXT) { self.init(frame: .zero); text = t; size = s; color = c }
    var onClick: (() -> Void)?
    override func draw(_ r: NSRect) {
        BG.setFill(); bounds.fill()
        var y: CGFloat = 0
        for line in text.split(separator: "\n", omittingEmptySubsequences: false) { put(String(line), NSPoint(x: 0, y: y), size, color); y += size + 4 }
    }
    override func mouseDown(with e: NSEvent) { onClick?() }
}

// ---------------------------------------------------------------- params
struct PSpec {
    let idx: Int, name: String, min: Double, max: Double, def: Double, curve: Int, label: String, unit: String
    var value: Double
    // curve: 0 lin, 1 exp, 2 int, 3 bool (Param.java)
    func toNorm(_ v: Double) -> Double {
        if max <= min { return 0 }
        if curve == 1 && min > 0 { return log(v / min) / log(max / min) }
        return (v - min) / (max - min)
    }
    func fromNorm(_ n: Double) -> Double {
        if curve == 1 && min > 0 { return min * pow(max / min, n) }
        let v = min + (max - min) * n
        return curve >= 2 ? v.rounded() : v
    }
    func clamp(_ v: Double) -> Double { Swift.max(min, Swift.min(max, curve >= 2 ? v.rounded() : v)) }
    func format(_ v: Double) -> String {
        if curve == 3 { return v > 0.5 ? "on" : "off" }
        if name == "enga" || name == "engb" { let i = Int(v); return i >= 0 && i < ENGINES.count ? ENGINES[i] : "\(i)" }
        if curve == 2 { return "\(Int(v))" + (unit.isEmpty ? "" : " " + unit) }
        let a = abs(v)
        let s = a >= 100 ? String(format: "%.0f", v) : a >= 10 ? String(format: "%.1f", v) : String(format: "%.2f", v)
        return unit.isEmpty ? s : s + " " + unit
    }
    static func parse(_ line: Substring) -> PSpec? {
        // p <i> <name> <min> <max> <def> <curve> <value> <label>|<unit>
        let f = line.split(separator: " ", maxSplits: 8, omittingEmptySubsequences: true)
        guard f.count >= 8, f[0] == "p", let i = Int(f[1]), let mn = Double(f[3]), let mx = Double(f[4]), let d = Double(f[5]),
              let c = Int(f[6]), let v = Double(f[7]) else { return nil }
        let lu = f.count > 8 ? f[8].split(separator: "|", omittingEmptySubsequences: false).map(String.init) : [String(f[2])]
        return PSpec(idx: i, name: String(f[2]), min: mn, max: mx, def: d, curve: c, label: lu[0], unit: lu.count > 1 ? lu[1] : "", value: v)
    }
}

// ---------------------------------------------------------------- tablets + remote (UDP)
final class Tablet {
    let ip: String
    var name: String
    var seen = Date()
    var status: [String: String] = [:]
    var statusAt = Date.distantPast
    var inGroup = true
    var sender: Sender?
    var paramsBuf: [PSpec] = []
    var old = false                     // an older Tafel (no remote control): audio only
    init(ip: String, name: String) { self.ip = ip; self.name = name }
    var alive: Bool { Date().timeIntervalSince(statusAt) < 3 || Date().timeIntervalSince(seen) < (old ? 8 : 5) }
    func d(_ k: String) -> Double { Double(status[k] ?? "") ?? 0 }
}

func udpSocket(bindPort: UInt16) -> Int32 {
    let fd = socket(AF_INET, SOCK_DGRAM, 0)
    var one: Int32 = 1
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, socklen_t(4))
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, socklen_t(4))
    var sa = sockaddr_in()
    sa.sin_family = sa_family_t(AF_INET)
    sa.sin_port = bindPort.bigEndian
    sa.sin_addr.s_addr = INADDR_ANY
    let r = withUnsafePointer(to: &sa) { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { bind(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) } }
    if r != 0 { log("can't listen on UDP \(bindPort): errno \(errno)") }
    return fd
}

func recvLoop(_ fd: Int32, _ handle: @escaping (String, String) -> Void) {
    Thread.detachNewThread {
        var buf = [UInt8](repeating: 0, count: 65536)
        while true {
            var from = sockaddr_in()
            var len = socklen_t(MemoryLayout<sockaddr_in>.size)
            let n = withUnsafeMutablePointer(to: &from) { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { recvfrom(fd, &buf, buf.count, 0, $0, &len) } }
            if n <= 0 { continue }
            var ip = [CChar](repeating: 0, count: 32)
            inet_ntop(AF_INET, &from.sin_addr, &ip, 32)
            let s = String(decoding: buf[0..<n], as: UTF8.self)
            let addr = String(cString: ip)
            if debugNet { log("udp from \(addr): \(s.prefix(40))") }
            DispatchQueue.main.async { handle(addr, s) }
        }
    }
}

final class Remote {
    let fd = udpSocket(bindPort: 0)
    var nextId = 1
    var pending: [String: (ip: String, text: String, tries: Int, at: Date)] = [:]
    var onReply: (String, String) -> Void = { _, _ in }

    init() {
        var one: Int32 = 1
        setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, socklen_t(4))
        recvLoop(fd) { [weak self] ip, s in
            guard let self else { return }
            for line in s.split(separator: "\n") {
                if line.hasPrefix("#"), let sp = line.firstIndex(of: " ") { self.pending.removeValue(forKey: ip + String(line[..<sp])) }
            }
            self.onReply(ip, s)
        }
        Timer.scheduledTimer(withTimeInterval: 0.08, repeats: true) { [weak self] _ in self?.resend() }
    }
    func send(_ ip: String, _ text: String) {
        var sa = sockaddr_in()
        sa.sin_family = sa_family_t(AF_INET)
        sa.sin_port = remotePort.bigEndian
        inet_pton(AF_INET, ip, &sa.sin_addr)
        let d = Array(text.utf8)
        _ = withUnsafePointer(to: &sa) { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { sendto(fd, d, d.count, 0, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) } }
    }
    /// commands that must arrive (memories, snapshots, the final fader value): resent until the tablet answers
    func sure(_ ip: String, _ text: String) {
        let id = "#\(nextId)"; nextId += 1
        let t = id + " " + text
        pending[ip + id] = (ip, t, 1, Date())
        send(ip, t)
    }
    func resend() {
        let now = Date()
        for (k, p) in pending where now.timeIntervalSince(p.at) > 0.25 {
            if p.tries >= 8 { pending.removeValue(forKey: k); continue }
            pending[k] = (p.ip, p.text, p.tries + 1, now)
            send(p.ip, p.text)
        }
    }
}

// ---------------------------------------------------------------- audio: one capture, one TCP stream per tablet
final class Sender {
    let ip: String
    let cond = NSCondition()
    var q: [Data] = []
    var qBytes = 0
    var running = true
    var fd: Int32 = -1
    var connected = false
    var sent = 0, dropped = 0
    var state = "connecting"
    init(ip: String) { self.ip = ip; Thread.detachNewThread { [weak self] in self?.loop() } }

    func push(_ d: Data) {
        cond.lock()
        if connected {
            q.append(d); qBytes += d.count
            // never more than ~1 s behind: a slow tablet drops its oldest audio, the others don't wait for it
            while qBytes > 176_400, !q.isEmpty { qBytes -= q.removeFirst().count; dropped += 1 }
            cond.signal()
        }
        cond.unlock()
    }
    func stop() {
        cond.lock(); running = false; cond.signal(); cond.unlock()
        if fd >= 0 { shutdown(fd, SHUT_RDWR) }
    }
    func connectTCP() -> Int32? {
        let fd = socket(AF_INET, SOCK_STREAM, 0)
        if fd < 0 { return nil }
        var one: Int32 = 1
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, socklen_t(4))
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, socklen_t(4))
        var sb: Int32 = 131072
        setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sb, socklen_t(4))
        var tv = timeval(tv_sec: 2, tv_usec: 0)
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))
        var sa = sockaddr_in()
        sa.sin_family = sa_family_t(AF_INET)
        sa.sin_port = linkPort.bigEndian
        inet_pton(AF_INET, ip, &sa.sin_addr)
        // non-blocking connect with a 2 s limit (a tablet that went away must not hang the thread)
        let fl = fcntl(fd, F_GETFL)
        _ = fcntl(fd, F_SETFL, fl | O_NONBLOCK)
        let r = withUnsafePointer(to: &sa) { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { Darwin.connect(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) } }
        if r != 0 && errno != EINPROGRESS { close(fd); return nil }
        var pfd = pollfd(fd: fd, events: Int16(POLLOUT), revents: 0)
        if poll(&pfd, 1, 2000) != 1 { close(fd); return nil }
        var err: Int32 = 0
        var el = socklen_t(4)
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el)
        if err != 0 { close(fd); return nil }
        _ = fcntl(fd, F_SETFL, fl)
        return fd
    }
    func sendAll(_ fd: Int32, _ d: Data) -> Bool {
        d.withUnsafeBytes { p -> Bool in
            var off = 0
            while off < d.count {
                let r = Darwin.send(fd, p.baseAddress! + off, d.count - off, 0)
                if r <= 0 { return false }
                off += r
            }
            return true
        }
    }
    func loop() {
        while true {
            cond.lock(); let run = running; cond.unlock()
            if !run { break }
            if fd < 0 {
                state = "connecting"
                guard let f = connectTCP() else { state = "not reachable"; Thread.sleep(forTimeInterval: 2); continue }
                var d = Data("TAFL".utf8)
                var r = UInt32(rate).littleEndian, ch = UInt16(2).littleEndian
                let name = Array("conductor".utf8)
                var nl = UInt16(name.count).littleEndian
                d.append(Data(bytes: &r, count: 4)); d.append(Data(bytes: &ch, count: 2)); d.append(Data(bytes: &nl, count: 2)); d.append(contentsOf: name)
                if !sendAll(f, d) { close(f); Thread.sleep(forTimeInterval: 2); continue }
                fd = f
                cond.lock(); q.removeAll(); qBytes = 0; connected = true; cond.unlock()
                state = "streaming"
            }
            cond.lock()
            while q.isEmpty && running { cond.wait(until: Date().addingTimeInterval(0.5)) }
            let batch = q; q.removeAll(); qBytes = 0
            cond.unlock()
            for d in batch where !sendAll(fd, d) {
                close(fd); fd = -1
                cond.lock(); connected = false; cond.unlock()
                state = "lost, reconnecting"
                break
            }
            sent += batch.reduce(0) { $0 + $1.count }
        }
        if fd >= 0 { close(fd); fd = -1 }
        state = "stopped"
    }
}

struct Dev { let id: AudioDeviceID; let name: String; let uid: String }

func cfString(_ id: AudioObjectID, _ sel: AudioObjectPropertySelector) -> String {
    var addr = AudioObjectPropertyAddress(mSelector: sel, mScope: kAudioObjectPropertyScopeGlobal, mElement: kAudioObjectPropertyElementMain)
    var s: Unmanaged<CFString>?
    var size = UInt32(MemoryLayout<Unmanaged<CFString>?>.size)
    guard AudioObjectGetPropertyData(id, &addr, 0, nil, &size, &s) == noErr, let v = s else { return "" }
    return v.takeRetainedValue() as String
}
func inputChannels(_ id: AudioDeviceID) -> Int {
    var addr = AudioObjectPropertyAddress(mSelector: kAudioDevicePropertyStreamConfiguration, mScope: kAudioObjectPropertyScopeInput, mElement: kAudioObjectPropertyElementMain)
    var size: UInt32 = 0
    guard AudioObjectGetPropertyDataSize(id, &addr, 0, nil, &size) == noErr, size > 0 else { return 0 }
    let buf = UnsafeMutableRawPointer.allocate(byteCount: Int(size), alignment: 16)
    defer { buf.deallocate() }
    guard AudioObjectGetPropertyData(id, &addr, 0, nil, &size, buf) == noErr else { return 0 }
    return UnsafeMutableAudioBufferListPointer(buf.assumingMemoryBound(to: AudioBufferList.self)).reduce(0) { $0 + Int($1.mNumberChannels) }
}
func inputDevices() -> [Dev] {
    var addr = AudioObjectPropertyAddress(mSelector: kAudioHardwarePropertyDevices, mScope: kAudioObjectPropertyScopeGlobal, mElement: kAudioObjectPropertyElementMain)
    var size: UInt32 = 0
    AudioObjectGetPropertyDataSize(AudioObjectID(kAudioObjectSystemObject), &addr, 0, nil, &size)
    var ids = [AudioDeviceID](repeating: 0, count: Int(size) / MemoryLayout<AudioDeviceID>.size)
    AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &addr, 0, nil, &size, &ids)
    return ids.filter { inputChannels($0) > 0 }.map { Dev(id: $0, name: cfString($0, kAudioObjectPropertyName), uid: cfString($0, kAudioDevicePropertyDeviceUID)) }
}

final class Capture {
    var queue: AudioQueueRef?
    var senders: [Sender] = []
    let lock = NSLock()
    var level: Float = 0
    func start(_ dev: Dev) -> Bool {
        var fmt = AudioStreamBasicDescription(mSampleRate: rate, mFormatID: kAudioFormatLinearPCM,
                                              mFormatFlags: kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked,
                                              mBytesPerPacket: 4, mFramesPerPacket: 1, mBytesPerFrame: 4, mChannelsPerFrame: 2,
                                              mBitsPerChannel: 16, mReserved: 0)
        let me = Unmanaged.passUnretained(self).toOpaque()
        let cb: AudioQueueInputCallback = { user, q, buf, _, _, _ in
            let c = Unmanaged<Capture>.fromOpaque(user!).takeUnretainedValue()
            let n = Int(buf.pointee.mAudioDataByteSize)
            let d = Data(bytes: buf.pointee.mAudioData, count: n)
            var pk: Int16 = 0
            d.withUnsafeBytes { p in for s in p.bindMemory(to: Int16.self) { let a = s == Int16.min ? Int16.max : abs(s); if a > pk { pk = a } } }
            c.level = max(Float(pk) / 32768, c.level * 0.85)
            c.lock.lock(); let ss = c.senders; c.lock.unlock()
            for s in ss { s.push(d) }
            AudioQueueEnqueueBuffer(q, buf, 0, nil)
        }
        guard AudioQueueNewInput(&fmt, cb, me, nil, nil, 0, &queue) == noErr, let q = queue else { return false }
        var uid = dev.uid as CFString
        AudioQueueSetProperty(q, kAudioQueueProperty_CurrentDevice, &uid, UInt32(MemoryLayout<CFString>.size))
        for _ in 0..<6 {
            var b: AudioQueueBufferRef?
            AudioQueueAllocateBuffer(q, 441 * 4 * 2, &b) // 20 ms
            if let b { AudioQueueEnqueueBuffer(q, b, 0, nil) }
        }
        return AudioQueueStart(q, nil) == noErr
    }
    func stop() {
        if let q = queue { AudioQueueStop(q, true); AudioQueueDispose(q, true) }
        queue = nil
        lock.lock(); let ss = senders; senders = []; lock.unlock()
        for s in ss { s.stop() }
    }
    func setTargets(_ ips: [String]) {
        lock.lock()
        let keep = senders.filter { ips.contains($0.ip) }
        let gone = senders.filter { !ips.contains($0.ip) }
        let add = ips.filter { ip in !senders.contains { $0.ip == ip } }.map { Sender(ip: $0) }
        senders = keep + add
        lock.unlock()
        for s in gone { s.stop() }
    }
    func sender(_ ip: String) -> Sender? { lock.lock(); defer { lock.unlock() }; return senders.first { $0.ip == ip } }
}

// ---------------------------------------------------------------- the window
final class Conductor: NSObject, NSWindowDelegate {
    let win: NSWindow
    let root = Flipped()
    let remote = Remote()
    let capture = Capture()
    var tablets: [String: Tablet] = [:]
    var rows: [String: TabletRow] = [:]
    let tabletBox = Flipped()
    var specs: [PSpec] = []
    var faders: [String: IkFader] = [:]
    let paramBox = Flipped()
    let paramScroll = NSScrollView()
    var engA: [IkButton] = [], engB: [IkButton] = []
    let status = Label("looking for tablets on wifi…", 11, TEXT2)
    let audioStatus = Label("", 11, TEXT2)
    let inMeter = Meter()
    var streamBtn: IkButton!
    var devPop = NSPopUpButton()
    var devs: [Dev] = []
    var streaming = false
    var lastParams = Date.distantPast
    var sendQ: [String: Double] = [:]          // fader moves waiting for the next 30 ms tick
    var lastMove: [String: Date] = [:]
    var settled: Set<String> = []
    var pollN = 0
    let driftLabel = Label("drift: off (every tablet gets exactly your value)", 10.5, TEXT2)

    override init() {
        win = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 1180, height: 780), styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered, defer: false)
        super.init()
        win.title = "tafel conductor"
        win.appearance = NSAppearance(named: .darkAqua)
        win.backgroundColor = BG
        win.delegate = self
        win.contentView = root
        root.wantsLayer = true
        root.layer?.backgroundColor = BG.cgColor
        build()
        win.center()
        win.makeKeyAndOrderFront(nil)

        // beacons
        let bfd = udpSocket(bindPort: beaconPort)
        recvLoop(bfd) { [weak self] ip, s in self?.beacon(ip, s) }
        remote.onReply = { [weak self] ip, s in self?.reply(ip, s) }
        Timer.scheduledTimer(withTimeInterval: 0.25, repeats: true) { [weak self] _ in self?.poll() }
        Timer.scheduledTimer(withTimeInterval: 0.03, repeats: true) { [weak self] _ in self?.flushMoves() }
        Timer.scheduledTimer(withTimeInterval: 0.3, repeats: true) { [weak self] _ in self?.driftTick() }
        // also ask: every tablet with remote control answers a broadcast ping (finds them even when beacons get lost)
        remote.send("255.255.255.255", "ping")
        Timer.scheduledTimer(withTimeInterval: 3, repeats: true) { [weak self] _ in self?.remote.send("255.255.255.255", "ping") }
    }

    func windowWillClose(_ notification: Notification) { capture.stop(); NSApp.terminate(nil) }

    // ------------------------------------------------ layout
    func place(_ v: NSView, _ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat, in p: NSView? = nil) {
        v.frame = NSRect(x: x, y: y, width: w, height: h); (p ?? root).addSubview(v)
    }

    func build() {
        place(Label("TAFEL CONDUCTOR", 13, TEXT), 20, 14, 300, 18)
        place(status, 20, 34, 400, 16)

        // left: tablets
        place(Label("tablets  (click the box: in the group · click a name: rename)", 10.5, MUTED), 20, 62, 420, 14)
        place(tabletBox, 20, 80, 420, 346)

        // left bottom: audio to every tablet in the group
        place(Label("AUDIO TO ALL", 11, TEXT), 20, 430, 200, 16)
        devPop.font = mono(11)
        place(devPop, 18, 452, 300, 24)
        streamBtn = IkButton("stream") { [weak self] in self?.toggleStream() }
        place(streamBtn, 330, 452, 110, 24)
        place(inMeter, 20, 484, 420, 8)
        place(audioStatus, 20, 500, 420, 120)
        refreshDevices()
        let rescan = IkButton("devices") { [weak self] in self?.refreshDevices() }
        place(rescan, 330, 426, 110, 22)

        // left bottom: group actions
        place(Label("ALL IN THE GROUP", 11, TEXT), 20, 630, 200, 16)
        let acts: [(String, () -> Void)] = [
            ("open neurosonde", { [weak self] in self?.all("power 9 1\nopen 9", sure: true) }),
            ("listen to mac", { [weak self] in self?.all("power 9 1\nroute 0 9 1\nlink", sure: true) }),
            ("copy lead → all", { [weak self] in self?.copyLead() }),
            ("all notes off", { [weak self] in self?.all("alloff", sure: true) }),
        ]
        for (i, a) in acts.enumerated() { place(IkButton(a.0, a.1), 20 + CGFloat(i % 2) * 212, 652 + CGFloat(i / 2) * 30, 206, 24) }
        let help = Label("memories / snapshots: click recalls, hold (or ⌥-click) keeps\nforget: hold · faders: drag, shift = fine, double-click = default", 10, MUTED)
        place(help, 20, 720, 440, 40)

        // right: Neurosonde
        let rx: CGFloat = 470
        place(Label("NEUROSONDE  ·  every change goes to all tablets in the group", 11, TEXT), rx, 40, 600, 16)
        let df = IkFader(PSpec(idx: -1, name: "drift", min: 0, max: 1, def: 0, curve: 0, label: "drift (tablets wander apart)", unit: "", value: 0))
        df.onChange = { [weak self] v in self?.setDrift(v) }
        place(df, rx, 58, 330, 20)
        place(driftLabel, rx + 340, 62, 350, 16)
        place(Label("layer a", 10.5, TEXT2), rx, 88, 60, 14)
        place(Label("layer b", 10.5, TEXT2), rx, 116, 60, 14)
        for (i, n) in ENGINES.enumerated() {
            let n = n == "shortwave" ? "sw" : n == "ear tones" ? "ear" : n
            let a = IkButton(n) { [weak self] in self?.setParam("enga", Double(i)) }
            let b = IkButton(n) { [weak self] in self?.setParam("engb", Double(i)) }
            place(a, rx + 62 + CGFloat(i) * 70, 84, 66, 22)
            place(b, rx + 62 + CGFloat(i) * 70, 112, 66, 22)
            engA.append(a); engB.append(b)
        }
        place(Label("memory", 10.5, TEXT2), rx, 148, 60, 14)
        for k in 0..<4 {
            let b = IkButton("m\(k + 1)") { [weak self] in self?.all("cmd 9 5 \(k)", sure: true) }
            b.alt = { [weak self] in self?.all("cmd 9 4 \(k)", sure: true) }
            place(b, rx + 62 + CGFloat(k) * 46, 144, 42, 22)
        }
        place(Label("snapshot", 10.5, TEXT2), rx + 246, 148, 70, 14)
        for k in 0..<8 {
            let b = IkButton("s\(k + 1)") { [weak self] in self?.all("cmd 9 11 \(k)", sure: true) }
            b.alt = { [weak self] in self?.all("cmd 9 10 \(k)", sure: true) }
            place(b, rx + 312 + CGFloat(k) * 38, 144, 34, 22)
        }
        let forget = IkButton("forget") { }
        forget.alt = { [weak self] in self?.all("cmd 9 1", sure: true) }
        place(forget, rx + 622, 144, 68, 22)

        paramScroll.documentView = paramBox
        paramScroll.hasVerticalScroller = true
        paramScroll.drawsBackground = true
        paramScroll.backgroundColor = BG
        paramScroll.scrollerStyle = .overlay
        place(paramScroll, rx, 180, 690, 580)
        paramScroll.autoresizingMask = [.height]
        place(Label("waiting for a tablet's parameters…", 11, MUTED), 0, 0, 400, 16, in: paramBox)
    }

    func refreshDevices() {
        devs = inputDevices()
        devPop.removeAllItems()
        devPop.addItems(withTitles: devs.map { $0.name })
        for pref in ["umleitung", "blackhole 2ch", "blackhole", "loopback", "soundflower"] {
            if let i = devs.firstIndex(where: { $0.name.lowercased().contains(pref) }) { devPop.selectItem(at: i); break }
        }
    }

    // ------------------------------------------------ tablets
    var group: [Tablet] { tablets.values.filter { $0.inGroup && $0.alive }.sorted { $0.name < $1.name } }
    var ctl: [Tablet] { group.filter { !$0.old } }   // the ones that take remote control
    var lead: Tablet? { group.first(where: { $0.status["neuro"] != nil }) ?? group.first(where: { !$0.old }) }

    func beacon(_ ip: String, _ s: String) {
        guard s.hasPrefix("TAFEL") else { return }
        var kv: [String: String] = [:]
        for w in s.split(separator: " ") { if let e = w.firstIndex(of: "=") { kv[String(w[..<e])] = String(w[w.index(after: e)...]) } }
        let old = kv["remote"] == nil                  // an older Tafel: no remote control, but it takes the audio
        if let t = tablets[ip] { t.seen = Date(); if let n = kv["name"], t.name != n { t.name = n; layoutTablets() } }
        else {
            let t = Tablet(ip: ip, name: kv["name"] ?? (old ? "older tafel ." + (ip.split(separator: ".").last.map(String.init) ?? ip) : ip))
            t.old = old
            tablets[ip] = t
            log("found \(t.name) \(ip)")
            remote.send(ip, "status")
            layoutTablets()
        }
    }

    func layoutTablets() {
        let list = tablets.values.sorted { $0.name < $1.name }
        for (ip, r) in rows where tablets[ip] == nil { r.removeFromSuperview(); rows.removeValue(forKey: ip) }
        for (i, t) in list.enumerated() {
            let r = rows[t.ip] ?? {
                let r = TabletRow(t, self)
                rows[t.ip] = r
                tabletBox.addSubview(r)
                return r
            }()
            r.frame = NSRect(x: 0, y: CGFloat(i) * 86, width: tabletBox.bounds.width, height: 84)
            r.update()
        }
        if streaming { capture.setTargets(group.map { $0.ip }) }
    }

    func poll() {
        for t in tablets.values where Date().timeIntervalSince(t.seen) < 30 { remote.send(t.ip, "status") }
        for t in tablets.values where Date().timeIntervalSince(t.seen) > 60 && Date().timeIntervalSince(t.statusAt) > 60 {
            tablets.removeValue(forKey: t.ip); layoutTablets(); return
        }
        for r in rows.values { r.update() }
        let g = group
        status.text = tablets.isEmpty ? "looking for tablets on wifi… (Tafel open, same network)"
            : "\(tablets.count) tablet\(tablets.count == 1 ? "" : "s") · \(g.count) in the group · lead: \(lead?.name ?? "-")"
        // parameters from the lead every 3 s (they also change on the tablets themselves)
        if let l = lead, Date().timeIntervalSince(lastParams) > 3 { lastParams = Date(); l.paramsBuf = []; remote.send(l.ip, "params 9") }
        inMeter.level = Double(capture.level)
        capture.level *= 0.7
        if streaming {
            var lines: [String] = []
            for t in g {
                let s = capture.sender(t.ip)
                lines.append(String(format: "%@  %@  %.1f MB%@", t.name, s?.state ?? "-", Double(s?.sent ?? 0) / 1_048_576,
                                    (s?.dropped ?? 0) > 0 ? "  (\(s!.dropped) late chunks dropped)" : ""))
            }
            pollN += 1
            if pollN % 40 == 0 { log(lines.joined(separator: " | ")) }
            audioStatus.text = "streaming \(devPop.titleOfSelectedItem ?? "") · 44.1k stereo · 1.4 Mbit/s each\n" + lines.joined(separator: "\n")
        } else {
            audioStatus.text = "pick the Mac input that carries your audio (umleitung, BlackHole…)\nand stream: every tablet in the group gets the same stereo\ninto its Tap (Neurosonde listens to the Tap)."
        }
    }

    func reply(_ ip: String, _ s: String) {
        if s.hasPrefix("pong "), tablets[ip] == nil {
            let f = s.split(separator: " ")
            beacon(ip, "TAFEL 47800 x remote=47802 name=" + (f.count > 1 ? String(f[1]).trimmingCharacters(in: .whitespacesAndNewlines) : ip))
        }
        guard let t = tablets[ip] else { return }
        if s.hasPrefix("pong ") { t.seen = Date() }
        for line in s.split(separator: "\n") {
            var l = line
            if l.hasPrefix("#"), let sp = l.firstIndex(of: " ") { l = l[l.index(after: sp)...] }
            if l.hasPrefix("status ") {
                var kv: [String: String] = [:]
                for w in l.split(separator: " ").dropFirst() { if let e = w.firstIndex(of: "=") { kv[String(w[..<e])] = String(w[w.index(after: e)...]) } }
                t.status = kv; t.statusAt = Date(); t.seen = Date()
                if let n = kv["name"], n != t.name { t.name = n; layoutTablets() }
                rows[ip]?.update()
                if t === lead { showEngines(kv) }
            } else if l.hasPrefix("p ") {
                if let p = PSpec.parse(l) { t.paramsBuf.append(p) }
            } else if l.hasPrefix("end ") {
                if t === lead { gotParams(t.paramsBuf) }
            }
        }
    }

    func showEngines(_ kv: [String: String]) {
        let a = Int(kv["enga"] ?? "") ?? -1, b = Int(kv["engb"] ?? "") ?? -1
        for (i, x) in engA.enumerated() { x.selected = i == a }
        for (i, x) in engB.enumerated() { x.selected = i == b }
    }

    func gotParams(_ ps: [PSpec]) {
        if ps.isEmpty { return }
        if specs.isEmpty { log("parameters from the lead: \(ps.count)") }
        if specs.map({ $0.name }) != ps.map({ $0.name }) {
            specs = ps
            paramBox.subviews.forEach { $0.removeFromSuperview() }
            faders = [:]
            let shown = ps.filter { $0.name != "enga" && $0.name != "engb" && $0.name != "ceiling" }
            let cols = 2, cw: CGFloat = 335, rh: CGFloat = 22
            let per = (shown.count + cols - 1) / cols
            for (i, p) in shown.enumerated() {
                let f = IkFader(p)
                f.onChange = { [weak self] v in self?.moved(p.name, v) }
                f.frame = NSRect(x: CGFloat(i / per) * (cw + 12), y: CGFloat(i % per) * rh, width: cw, height: rh - 2)
                paramBox.addSubview(f)
                faders[p.name] = f
            }
            paramBox.frame = NSRect(x: 0, y: 0, width: 680, height: CGFloat(per) * rh + 10)
        } else {
            for p in ps {
                guard let f = faders[p.name] else { continue }
                if Date().timeIntervalSince(f.touched) > 2.5 && sendQ[p.name] == nil && !(drift > 0 && controlled.contains(p.name)) { f.value = p.value }
            }
        }
    }

    // ------------------------------------------------ sending
    func all(_ cmd: String, sure: Bool) {
        for t in ctl { if sure { remote.sure(t.ip, cmd) } else { remote.send(t.ip, cmd) } }
    }
    func setParam(_ name: String, _ v: Double) {
        all("set 9 \(name) \(v)", sure: true)
        faders[name]?.value = v
        if name == "enga" { for (i, x) in engA.enumerated() { x.selected = Double(i) == v } }
        if name == "engb" { for (i, x) in engB.enumerated() { x.selected = Double(i) == v } }
    }
    func moved(_ name: String, _ v: Double) {
        sendQ[name] = v; lastMove[name] = Date(); settled.remove(name)
        if let f = faders[name], f.spec.curve < 2 { controlled.insert(name) }
    }
    /// moves go out at most every 30 ms (lossy, fine while dragging); the last value is sent once more until confirmed
    func flushMoves() {
        let g = ctl
        for (k, v) in sendQ { for t in g { remote.send(t.ip, String(format: "set 9 %@ %.6g", k, drifted(k, v, t.ip))) } }
        sendQ.removeAll()
        let now = Date()
        for (k, at) in lastMove where now.timeIntervalSince(at) > 0.3 && !settled.contains(k) {
            settled.insert(k)
            if let f = faders[k] { for t in g { remote.sure(t.ip, String(format: "set 9 %@ %.6g", k, drifted(k, f.value, t.ip))) } }
        }
    }

    // ------------------------------------------------ drift: every tablet wanders a little from what you set
    // Each tablet has its own slow offset per parameter (two slow sines, 20-100 s, random phases): the drift fader
    // scales it, up to +-20 % of the parameter's range. Only the parameters you move from here, never switches or
    // engine choices. At 0 every tablet gets exactly your value again.
    var drift: Double = 0
    var controlled: Set<String> = []
    var driftSeeds: [String: (Double, Double, Double, Double)] = [:]
    let t0 = Date()
    func driftOffset(_ name: String, _ ip: String) -> Double {
        let key = ip + "/" + name
        let s = driftSeeds[key] ?? {
            let v = (Double.random(in: 0.01...0.05), Double.random(in: 0...(2 * .pi)), Double.random(in: 0.01...0.05), Double.random(in: 0...(2 * .pi)))
            driftSeeds[key] = v
            return v
        }()
        let t = Date().timeIntervalSince(t0)
        return 0.6 * sin(2 * .pi * s.0 * t + s.1) + 0.4 * sin(2 * .pi * s.2 * t + s.3)
    }
    func drifted(_ name: String, _ v: Double, _ ip: String) -> Double {
        guard drift > 0, controlled.contains(name), let f = faders[name], f.spec.curve < 2 else { return v }
        let n = max(0, min(1, f.spec.toNorm(v) + drift * 0.2 * driftOffset(name, ip)))
        return f.spec.clamp(f.spec.fromNorm(n))
    }
    /// every 300 ms: the drifting values to each tablet (lossy is fine, the next one follows)
    func driftTick() {
        guard drift > 0 else { return }
        for t in ctl { for k in controlled where sendQ[k] == nil { if let f = faders[k] { remote.send(t.ip, String(format: "set 9 %@ %.6g", k, drifted(k, f.value, t.ip))) } } }
    }
    func setDrift(_ v: Double) {
        let was = drift
        drift = v
        if v == 0 && was > 0 {   // back to exactly what you set, everywhere
            for t in ctl { for k in controlled { if let f = faders[k] { remote.sure(t.ip, String(format: "set 9 %@ %.6g", k, f.value)) } } }
        }
        driftLabel.text = drift > 0 ? String(format: "drift %.0f%%: %d parameter%@ wandering apart, tablet to tablet", drift * 100, controlled.count, controlled.count == 1 ? "" : "s")
            : "drift: off (every tablet gets exactly your value)"
    }
    func copyLead() {
        guard let l = lead else { return }
        let others = ctl.filter { $0 !== l }
        if others.isEmpty { return }
        var cmds: [String] = []
        for p in specs { cmds.append(String(format: "set 9 %@ %.6g", p.name, faders[p.name]?.value ?? p.value)) }
        // in a few packets (one sure command per param would be many round trips)
        for t in others { for chunk in stride(from: 0, to: cmds.count, by: 12) { remote.send(t.ip, cmds[chunk..<min(cmds.count, chunk + 12)].joined(separator: "\n")) } }
        if let a = l.status["enga"], let b = l.status["engb"] { for t in others { remote.sure(t.ip, "set 9 enga \(a)"); remote.sure(t.ip, "set 9 engb \(b)") } }
    }

    func toggleStream() {
        if streaming {
            capture.stop(); streaming = false; streamBtn.title = "stream"; streamBtn.selected = false
            return
        }
        let i = devPop.indexOfSelectedItem
        guard i >= 0, i < devs.count else { return }
        if !capture.start(devs[i]) { audioStatus.text = "can't open \(devs[i].name) (microphone permission for this app?)"; return }
        streaming = true; streamBtn.title = "stop"; streamBtn.selected = true
        capture.setTargets(group.map { $0.ip })
        // the tablets take the stream as their Tap and Neurosonde listens to it
        all("power 9 1\nroute 0 9 1", sure: true)
    }

    func rename(_ t: Tablet) {
        let a = NSAlert()
        a.messageText = "name for \(t.name) (\(t.ip))"
        let f = NSTextField(frame: NSRect(x: 0, y: 0, width: 220, height: 24))
        f.stringValue = t.name
        a.accessoryView = f
        a.addButton(withTitle: "rename"); a.addButton(withTitle: "cancel")
        a.window.initialFirstResponder = f
        if a.runModal() == .alertFirstButtonReturn {
            let n = f.stringValue.trimmingCharacters(in: .whitespaces)
            if !n.isEmpty { remote.sure(t.ip, "name \(n)"); t.name = n; layoutTablets() }
        }
    }
}

final class TabletRow: Flipped {
    let t: Tablet
    weak var c: Conductor?
    let box: IkButton
    let name = Label("", 12, TEXT)
    let info = Label("", 10.5, TEXT2)
    let meter = Meter()
    init(_ t: Tablet, _ c: Conductor) {
        self.t = t; self.c = c
        box = IkButton("") { }
        super.init(frame: .zero)
        box.action = { [weak self] in
            guard let s = self else { return }
            s.t.inGroup.toggle(); s.update(); s.c?.layoutTablets()
        }
        box.frame = NSRect(x: 0, y: 2, width: 18, height: 18); addSubview(box)
        name.frame = NSRect(x: 28, y: 2, width: 250, height: 16); addSubview(name)
        name.onClick = { [weak self] in if let s = self { s.c?.rename(s.t) } }
        let open = IkButton("open") { [weak self] in if let s = self { s.c?.remote.sure(s.t.ip, "power 9 1\nopen 9") } }
        open.frame = NSRect(x: 340, y: 0, width: 80, height: 20); addSubview(open)
        info.frame = NSRect(x: 28, y: 22, width: 392, height: 50); addSubview(info)
        meter.frame = NSRect(x: 28, y: 74, width: 392, height: 5); addSubview(meter)
    }
    required init?(coder: NSCoder) { fatalError() }
    override func draw(_ r: NSRect) { BG.setFill(); bounds.fill(); EDGE.setFill(); NSRect(x: 0, y: bounds.height - 1, width: bounds.width, height: 1).fill() }
    func update() {
        box.title = t.inGroup ? "■" : ""
        box.selected = t.inGroup
        let alive = Date().timeIntervalSince(t.statusAt) < 2
        name.text = t.name + "   " + t.ip + (alive ? "" : "   (not answering)")
        name.color = alive ? TEXT : MUTED
        let s = t.status
        if t.old { info.text = "an older Tafel: it takes the audio, but update it\n(dist/install-all.sh over USB) to control it from here"; name.color = TEXT; name.text = t.name + "   " + t.ip; return }
        if s.isEmpty { info.text = "…"; return }
        var a = String(format: "cpu %.0f%%  peak %.0f%%  out %.2f  %@", t.d("cpu") * 100, t.d("cpupeak") * 100, t.d("out"), s["link"] == "1" ? "· mac audio in" : "· no mac audio")
        if s["neuro"] == "1" {
            let ea = Int(t.d("enga")), eb = Int(t.d("engb"))
            a += String(format: "\nneurosonde %@ · %@ / %@\n%.0f frames heard · input %.0f dB",
                        s["woke"] == "1" ? "learning" : "below the gate", ENGINES[safe: ea] ?? "?", ENGINES[safe: eb] ?? "?", t.d("learned"), t.d("inloud"))
        } else { a += "\nneurosonde off" }
        info.text = a
        meter.level = t.d("out")
    }
}

extension Array { subscript(safe i: Int) -> Element? { i >= 0 && i < count ? self[i] : nil } }

// ---------------------------------------------------------------- app
let app = NSApplication.shared
app.setActivationPolicy(.regular)
let menu = NSMenu()
let item = NSMenuItem()
menu.addItem(item)
let sub = NSMenu()
sub.addItem(NSMenuItem(title: "Quit tafel conductor", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q"))
item.submenu = sub
app.mainMenu = menu
let conductor = Conductor()
// scripting / tests: --move <param> <value> (as if you moved its fader), --drift <0..1>
var scripted = false
Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { t in
    let a = CommandLine.arguments
    guard a.contains("--move") || a.contains("--drift") else { t.invalidate(); return }
    if conductor.faders.isEmpty { return }      // wait for a tablet's parameters
    t.invalidate()
    if let i = a.firstIndex(of: "--move"), i + 2 < a.count, let v = Double(a[i + 2]), let f = conductor.faders[a[i + 1]] { f.touched = Date(); f.value = v; conductor.moved(a[i + 1], v) }
    if let i = a.firstIndex(of: "--drift"), i + 1 < a.count, let v = Double(a[i + 1]) { conductor.setDrift(v) }
    log("scripted: moved + drift set"); scripted = true
}
if let i = CommandLine.arguments.firstIndex(of: "--stream") {
    let want = i + 1 < CommandLine.arguments.count ? CommandLine.arguments[i + 1].lowercased() : ""
    DispatchQueue.main.asyncAfter(deadline: .now() + 3) {
        if !want.isEmpty, let k = conductor.devs.firstIndex(where: { $0.name.lowercased().contains(want) }) { conductor.devPop.selectItem(at: k) }
        conductor.toggleStream()
    }
}
app.activate(ignoringOtherApps: true)
app.run()
