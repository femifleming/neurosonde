package com.femi.tafel;

import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.BufferedInputStream;
import java.io.InputStream;

/** Minimal WAV reader (PCM 16/24/32-bit int, 32-bit float; any rate, 1-2+ channels) straight into a module slot. */
public final class Wav {
    static int le32(byte[] b, int o) { return (b[o] & 255) | (b[o + 1] & 255) << 8 | (b[o + 2] & 255) << 16 | (b[o + 3] & 255) << 24; }
    static int le16(byte[] b, int o) { return (b[o] & 255) | (b[o + 1] & 255) << 8; }

    public static boolean loadToModule(String path, String name, int mod, int slot) {
        try { return load(new BufferedInputStream(new FileInputStream(new File(path)), 65536), name, mod, slot); }
        catch (Exception e) { return false; }
    }

    public static boolean load(InputStream in, String name, int mod, int slot) throws java.io.IOException {
        DataInputStream d = new DataInputStream(in);
        byte[] hdr = new byte[12];
        d.readFully(hdr);
        if (hdr[0] != 'R' || hdr[8] != 'W') return false;
        int fmt = 1, ch = 2, rate = 44100, bits = 16;
        byte[] ck = new byte[8];
        while (true) {
            d.readFully(ck);
            int len = le32(ck, 4);
            String id = new String(ck, 0, 4, "US-ASCII");
            if (id.equals("fmt ")) {
                byte[] f = new byte[len];
                d.readFully(f);
                fmt = le16(f, 0); ch = le16(f, 2); rate = le32(f, 4); bits = le16(f, 14);
                if (fmt == 0xFFFE && len >= 26) fmt = le16(f, 24);
                if ((len & 1) == 1) d.skipBytes(1);
            } else if (id.equals("data")) {
                long h = Native.sampleNew(name, rate);
                int bps = bits / 8, frameBytes = bps * ch;
                int framesTotal = len > 0 ? len / frameBytes : Integer.MAX_VALUE;
                byte[] buf = new byte[frameBytes * 4096];
                short[] pcm = new short[ch * 4096];
                int done = 0;
                while (done < framesTotal) {
                    int want = Math.min(4096, framesTotal - done);
                    int got = 0;
                    while (got < want * frameBytes) {
                        int r = d.read(buf, got, want * frameBytes - got);
                        if (r < 0) break;
                        got += r;
                    }
                    int fr = got / frameBytes;
                    if (fr == 0) break;
                    for (int i = 0; i < fr * ch; i++) {
                        int o = i * bps;
                        short s;
                        if (fmt == 3 && bits == 32) s = (short) Math.max(-32768, Math.min(32767, Float.intBitsToFloat(le32(buf, o)) * 32767f));
                        else if (bits == 16) s = (short) le16(buf, o);
                        else if (bits == 24) s = (short) (((buf[o + 1] & 255) | (buf[o + 2] << 8)));
                        else if (bits == 32) s = (short) (le32(buf, o) >> 16);
                        else s = (short) (((buf[o] & 255) - 128) << 8);
                        pcm[i] = s;
                    }
                    if (!Native.sampleAppend(h, pcm, fr, ch)) break;
                    done += fr;
                    if (fr < want) break;
                }
                return Native.sampleFinish(h, mod, slot);
            } else {
                d.skipBytes(len + (len & 1));
            }
        }
    }

    private Wav() {}
}
