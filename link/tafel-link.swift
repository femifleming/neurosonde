// tafel-link: stream a Mac audio device (umleitung, BlackHole, any input) into the tablet's Tap.
//
//   tafel-link                 capture "umleitung" (or the first loopback device found) and connect
//   tafel-link --list          list input devices
//   tafel-link --device NAME   capture that device (substring match)
//   tafel-link --wifi          skip USB, find the tablet by its WiFi beacon (UDP 47801)
//   tafel-link --host IP       connect to this address directly
//
// USB: uses `adb forward tcp:47800 tcp:47800` and connects to 127.0.0.1 (lowest latency).
// Protocol: "TAFL" u32 rate u16 channels u16 nameLen name, then s16le interleaved PCM.
// Build: swiftc -O link/tafel-link.swift -o link/tafel-link
import AudioToolbox
import CoreAudio
import Foundation

setvbuf(stdout, nil, _IOLBF, 0)
let port: UInt16 = 47800
let beaconPort: UInt16 = 47801
let rate: Double = 44100

// ---------------------------------------------------------------- devices
struct Dev { let id: AudioDeviceID; let name: String; let uid: String; let inputs: Int }

func prop<T>(_ id: AudioObjectID, _ sel: AudioObjectPropertySelector, _ scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal, _ def: T) -> T {
    var addr = AudioObjectPropertyAddress(mSelector: sel, mScope: scope, mElement: kAudioObjectPropertyElementMain)
    var v = def
    var size = UInt32(MemoryLayout<T>.size)
    AudioObjectGetPropertyData(id, &addr, 0, nil, &size, &v)
    return v
}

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
    let list = UnsafeMutableAudioBufferListPointer(buf.assumingMemoryBound(to: AudioBufferList.self))
    return list.reduce(0) { $0 + Int($1.mNumberChannels) }
}

func devices() -> [Dev] {
    var addr = AudioObjectPropertyAddress(mSelector: kAudioHardwarePropertyDevices, mScope: kAudioObjectPropertyScopeGlobal, mElement: kAudioObjectPropertyElementMain)
    var size: UInt32 = 0
    AudioObjectGetPropertyDataSize(AudioObjectID(kAudioObjectSystemObject), &addr, 0, nil, &size)
    var ids = [AudioDeviceID](repeating: 0, count: Int(size) / MemoryLayout<AudioDeviceID>.size)
    AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &addr, 0, nil, &size, &ids)
    return ids.map { Dev(id: $0, name: cfString($0, kAudioObjectPropertyName), uid: cfString($0, kAudioDevicePropertyDeviceUID), inputs: inputChannels($0)) }
        .filter { $0.inputs > 0 }
}

// ---------------------------------------------------------------- args
var args = Array(CommandLine.arguments.dropFirst())
func flag(_ f: String) -> Bool { if let i = args.firstIndex(of: f) { args.remove(at: i); return true }; return false }
func opt(_ f: String) -> String? { if let i = args.firstIndex(of: f), i + 1 < args.count { let v = args[i + 1]; args.removeSubrange(i...i + 1); return v }; return nil }

if flag("--list") {
    for d in devices() { print("\(d.name)  (\(d.inputs) in)") }
    exit(0)
}
let wantWifi = flag("--wifi")
let hostArg = opt("--host")
let devArg = opt("--device")

let all = devices()
let dev: Dev? = {
    if let want = devArg?.lowercased() { return all.first { $0.name.lowercased().contains(want) } }
    for pref in ["umleitung", "blackhole 2ch", "blackhole", "loopback", "soundflower"] {
        if let d = all.first(where: { $0.name.lowercased().contains(pref) }) { return d }
    }
    return nil
}()
guard let dev else {
    print("no loopback device found. inputs: " + all.map { $0.name }.joined(separator: ", "))
    print("use --device NAME")
    exit(1)
}
print("capturing: \(dev.name)")

// ---------------------------------------------------------------- connection
func run(_ cmd: String, _ a: [String]) -> (Int32, String) {
    let p = Process()
    p.executableURL = URL(fileURLWithPath: "/usr/bin/env")
    p.arguments = [cmd] + a
    let pipe = Pipe()
    p.standardOutput = pipe
    p.standardError = pipe
    do { try p.run() } catch { return (-1, "") }
    p.waitUntilExit()
    let out = String(data: pipe.fileHandleForReading.readDataToEndOfFile(), encoding: .utf8) ?? ""
    return (p.terminationStatus, out)
}

func connectTCP(_ host: String) -> Int32? {
    let fd = socket(AF_INET, SOCK_STREAM, 0)
    if fd < 0 { return nil }
    var one: Int32 = 1
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, socklen_t(MemoryLayout<Int32>.size))
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, socklen_t(MemoryLayout<Int32>.size))
    var sa = sockaddr_in()
    sa.sin_family = sa_family_t(AF_INET)
    sa.sin_port = port.bigEndian
    inet_pton(AF_INET, host, &sa.sin_addr)
    let r = withUnsafePointer(to: &sa) { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { connect(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) } }
    if r != 0 { close(fd); return nil }
    return fd
}

func usbHost() -> String? {
    let (st, out) = run("adb", ["devices"])
    guard st == 0, out.split(separator: "\n").dropFirst().contains(where: { $0.hasSuffix("device") }) else { return nil }
    let (fs, _) = run("adb", ["forward", "tcp:\(port)", "tcp:\(port)"])
    return fs == 0 ? "127.0.0.1" : nil
}

func beaconHost(timeout: Double) -> String? {
    let fd = socket(AF_INET, SOCK_DGRAM, 0)
    var one: Int32 = 1
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, socklen_t(MemoryLayout<Int32>.size))
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, socklen_t(MemoryLayout<Int32>.size))
    var tv = timeval(tv_sec: 1, tv_usec: 0)
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))
    var sa = sockaddr_in()
    sa.sin_family = sa_family_t(AF_INET)
    sa.sin_port = beaconPort.bigEndian
    sa.sin_addr.s_addr = INADDR_ANY
    _ = withUnsafePointer(to: &sa) { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { bind(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) } }
    defer { close(fd) }
    let end = Date().addingTimeInterval(timeout)
    var buf = [UInt8](repeating: 0, count: 256)
    while Date() < end {
        var from = sockaddr_in()
        var len = socklen_t(MemoryLayout<sockaddr_in>.size)
        let n = withUnsafeMutablePointer(to: &from) { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { recvfrom(fd, &buf, buf.count, 0, $0, &len) } }
        if n > 5, String(bytes: buf[0..<5], encoding: .ascii) == "TAFEL" {
            var ip = [CChar](repeating: 0, count: 32)
            inet_ntop(AF_INET, &from.sin_addr, &ip, 32)
            return String(cString: ip)
        }
    }
    return nil
}

func findTablet() -> Int32? {
    if let h = hostArg { return connectTCP(h) }
    if !wantWifi, let h = usbHost(), let fd = connectTCP(h) { print("connected over usb"); return fd }
    print("looking for the tablet on wifi…")
    if let h = beaconHost(timeout: 6), let fd = connectTCP(h) { print("connected over wifi to \(h)"); return fd }
    return nil
}

// ---------------------------------------------------------------- capture (AudioQueue on the chosen device)
final class Link {
    var fd: Int32 = -1
    var sent = 0
    let lock = NSLock()
    func send(_ p: UnsafeRawPointer, _ n: Int) -> Bool {
        lock.lock(); defer { lock.unlock() }
        if fd < 0 { return false }
        var off = 0
        while off < n {
            let r = Darwin.send(fd, p + off, n - off, 0)
            if r <= 0 { close(fd); fd = -1; return false }
            off += r
        }
        sent += n
        return true
    }
}
let link = Link()

var fmt = AudioStreamBasicDescription(mSampleRate: rate, mFormatID: kAudioFormatLinearPCM,
                                      mFormatFlags: kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked,
                                      mBytesPerPacket: 4, mFramesPerPacket: 1, mBytesPerFrame: 4, mChannelsPerFrame: 2,
                                      mBitsPerChannel: 16, mReserved: 0)
var queue: AudioQueueRef?
let cb: AudioQueueInputCallback = { _, q, buf, _, _, _ in
    _ = link.send(buf.pointee.mAudioData, Int(buf.pointee.mAudioDataByteSize))
    AudioQueueEnqueueBuffer(q, buf, 0, nil)
}
guard AudioQueueNewInput(&fmt, cb, nil, nil, nil, 0, &queue) == noErr, let q = queue else { print("can't open audio input"); exit(1) }
var uid = dev.uid as CFString
AudioQueueSetProperty(q, kAudioQueueProperty_CurrentDevice, &uid, UInt32(MemoryLayout<CFString>.size))
for _ in 0..<6 {
    var b: AudioQueueBufferRef?
    AudioQueueAllocateBuffer(q, 441 * 4 * 2, &b) // 20 ms
    if let b { AudioQueueEnqueueBuffer(q, b, 0, nil) }
}

func handshake(_ fd: Int32) -> Bool {
    var d = Data("TAFL".utf8)
    var r = UInt32(rate).littleEndian, ch = UInt16(2).littleEndian
    let name = Array((Host.current().localizedName ?? "mac").utf8.prefix(64))
    var nl = UInt16(name.count).littleEndian
    d.append(Data(bytes: &r, count: 4)); d.append(Data(bytes: &ch, count: 2)); d.append(Data(bytes: &nl, count: 2)); d.append(contentsOf: name)
    return d.withUnsafeBytes { p in Darwin.send(fd, p.baseAddress!, d.count, 0) == d.count }
}

AudioQueueStart(q, nil)
print("streaming \(dev.name) → tablet (ctrl-c to stop). On the tablet: TAP → mac link.")
signal(SIGPIPE, SIG_IGN)
while true {
    if link.fd < 0 {
        if let fd = findTablet(), handshake(fd) {
            link.lock.lock(); link.fd = fd; link.lock.unlock()
        } else {
            print("tablet not found (is Tafel open? USB plugged in or same WiFi?) — retrying")
            sleep(2)
            continue
        }
    }
    sleep(5)
    if link.fd >= 0 { print(String(format: "%.1f MB sent", Double(link.sent) / 1_048_576)) }
    else { print("connection lost, reconnecting…") }
}
