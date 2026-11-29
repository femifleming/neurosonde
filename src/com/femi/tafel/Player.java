package com.femi.tafel;

import android.media.MediaCodec;
import android.media.MediaExtractor;
import android.media.MediaFormat;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.HashMap;

/**
 * Decodes a file or http(s) URL (MediaExtractor + MediaCodec, audio tracks only - the tablet has a single
 * video decoder and we never touch it) and streams PCM into the Tap at the source's own rate (the engine
 * resamples). Play / pause / seek / loop / stop; one Player feeds the Tap at a time (Tap.java owns it).
 * Also: decodeToSample() loads a whole file into a module slot.
 */
public class Player {
    public interface Listener { void state(Player p); }

    public final String uri, title;
    public volatile boolean paused, loop, stopped, failed, ended;
    public volatile long durationUs, positionUs;
    public volatile String error = "";
    public volatile int rate, channels;
    private volatile long seekTo = -1;
    private Thread thread;
    private int pushedLog;
    public Listener listener;

    public Player(String uri, String title) { this.uri = uri; this.title = title; }

    public void start() {
        thread = new Thread(new Runnable() { public void run() { loop(); } }, "tafel-player");
        thread.setPriority(Thread.MAX_PRIORITY - 1);
        thread.start();
    }

    public void stop() { stopped = true; if (thread != null) thread.interrupt(); }
    public void seek(float frac) { if (durationUs > 0) { seekTo = (long) (frac * durationUs); Native.tapFlush(); } }
    public boolean live() { return durationUs <= 0; }

    static MediaExtractor open(String uri) throws Exception {
        MediaExtractor ex = new MediaExtractor();
        if (uri.startsWith("http://") || uri.startsWith("https://")) {
            HashMap<String, String> h = new HashMap<String, String>();
            h.put("User-Agent", "Mozilla/5.0 (Linux; Android 4.4) Tafel");
            ex.setDataSource(Net.viaProxy(uri), h);
        } else ex.setDataSource(uri);
        return ex;
    }

    static int audioTrack(MediaExtractor ex) {
        for (int i = 0; i < ex.getTrackCount(); i++) {
            String mime = ex.getTrackFormat(i).getString(MediaFormat.KEY_MIME);
            if (mime != null && mime.startsWith("audio/")) return i;
        }
        return -1;
    }

    private void notifyState() { if (listener != null) listener.state(this); }

    private void loop() {
        MediaExtractor ex = null;
        MediaCodec dec = null;
        try {
            ex = open(uri);
            int t = audioTrack(ex);
            if (t < 0) throw new Exception("no audio track");
            ex.selectTrack(t);
            MediaFormat f = ex.getTrackFormat(t);
            rate = f.getInteger(MediaFormat.KEY_SAMPLE_RATE);
            channels = f.getInteger(MediaFormat.KEY_CHANNEL_COUNT);
            durationUs = f.containsKey(MediaFormat.KEY_DURATION) ? f.getLong(MediaFormat.KEY_DURATION) : 0;
            dec = MediaCodec.createDecoderByType(f.getString(MediaFormat.KEY_MIME));
            dec.configure(f, null, null, 0);
            dec.start();
            android.util.Log.i("tafel", "player: " + uri + " rate=" + rate + " ch=" + channels + " dur=" + durationUs + " mime=" + f.getString(MediaFormat.KEY_MIME));
            Native.tapTarget(22050);
            Native.tapLive(live());
            notifyState();
            ByteBuffer[] ins = dec.getInputBuffers(), outs = dec.getOutputBuffers();
            MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
            boolean inEos = false;
            short[] pcm = new short[16384];
            while (!stopped) {
                if (seekTo >= 0) {
                    ex.seekTo(seekTo, MediaExtractor.SEEK_TO_CLOSEST_SYNC);
                    dec.flush();
                    inEos = false;
                    seekTo = -1;
                    Native.tapFlush();
                }
                if (paused) { Thread.sleep(30); continue; }
                if (!inEos) {
                    int ii = dec.dequeueInputBuffer(5000);
                    if (ii >= 0) {
                        int n = ex.readSampleData(ins[ii], 0);
                        if (n < 0) { dec.queueInputBuffer(ii, 0, 0, 0, MediaCodec.BUFFER_FLAG_END_OF_STREAM); inEos = true; }
                        else { dec.queueInputBuffer(ii, 0, n, ex.getSampleTime(), 0); ex.advance(); }
                    }
                }
                int oi = dec.dequeueOutputBuffer(info, 5000);
                if (oi >= 0) {
                    if (info.size > 0) {
                        ByteBuffer b = outs[oi];
                        b.position(info.offset);
                        b.limit(info.offset + info.size);
                        int samples = info.size / 2;
                        if (pcm.length < samples) pcm = new short[samples];
                        b.order(ByteOrder.LITTLE_ENDIAN).asShortBuffer().get(pcm, 0, samples);
                        int frames = samples / Math.max(1, channels);
                        // wait for room (files run at real time; live streams never block long)
                        while (!stopped && seekTo < 0 && Native.tapSpace() < frames + 2048) Thread.sleep(10);
                        if (seekTo < 0) Native.tapPush(pcm, frames, channels, rate);
                        if (pushedLog++ < 3) android.util.Log.i("tafel", "player pushed " + frames + " frames, tap fill " + Native.tapFill());
                        positionUs = info.presentationTimeUs;
                    }
                    dec.releaseOutputBuffer(oi, false);
                    if ((info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) {
                        if (loop && !live()) { ex.seekTo(0, MediaExtractor.SEEK_TO_CLOSEST_SYNC); dec.flush(); inEos = false; }
                        else { ended = true; break; }
                    }
                } else if (oi == MediaCodec.INFO_OUTPUT_BUFFERS_CHANGED) outs = dec.getOutputBuffers();
                else if (oi == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                    MediaFormat of = dec.getOutputFormat();
                    rate = of.getInteger(MediaFormat.KEY_SAMPLE_RATE);
                    channels = of.getInteger(MediaFormat.KEY_CHANNEL_COUNT);
                }
            }
        } catch (InterruptedException ie) {
            // stopped
        } catch (Throwable e) {
            failed = true;
            error = String.valueOf(e.getMessage());
            android.util.Log.w("tafel", "player failed: " + uri, e);
        } finally {
            try { if (dec != null) { dec.stop(); dec.release(); } } catch (Throwable ignored) {}
            try { if (ex != null) ex.release(); } catch (Throwable ignored) {}
            notifyState();
        }
    }

    public interface Done { void done(boolean ok, String msg); }

    /** Decode a whole file/URL (up to 3 minutes) into a module's sample slot, on a background thread. */
    public static void decodeToSample(final String uri, final String name, final int mod, final int slot, final Done done) {
        new Thread(new Runnable() { public void run() {
            boolean ok = false;
            String msg = "";
            MediaExtractor ex = null;
            MediaCodec dec = null;
            long h = 0;
            try {
                if (uri.toLowerCase().endsWith(".wav")) {
                    ok = Wav.loadToModule(uri, name, mod, slot);
                    if (!ok) msg = "could not read wav";
                    final boolean fok = ok; final String fm = msg;
                    if (done != null) done.done(fok, fm);
                    return;
                }
                ex = open(uri);
                int t = audioTrack(ex);
                if (t < 0) throw new Exception("no audio track");
                ex.selectTrack(t);
                MediaFormat f = ex.getTrackFormat(t);
                int rate = f.getInteger(MediaFormat.KEY_SAMPLE_RATE), ch = f.getInteger(MediaFormat.KEY_CHANNEL_COUNT);
                dec = MediaCodec.createDecoderByType(f.getString(MediaFormat.KEY_MIME));
                dec.configure(f, null, null, 0);
                dec.start();
                ByteBuffer[] ins = dec.getInputBuffers(), outs = dec.getOutputBuffers();
                MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
                boolean inEos = false, rateKnown = false;
                short[] pcm = new short[16384];
                while (true) {
                    if (!inEos) {
                        int ii = dec.dequeueInputBuffer(5000);
                        if (ii >= 0) {
                            int n = ex.readSampleData(ins[ii], 0);
                            if (n < 0) { dec.queueInputBuffer(ii, 0, 0, 0, MediaCodec.BUFFER_FLAG_END_OF_STREAM); inEos = true; }
                            else { dec.queueInputBuffer(ii, 0, n, ex.getSampleTime(), 0); ex.advance(); }
                        }
                    }
                    int oi = dec.dequeueOutputBuffer(info, 5000);
                    if (oi >= 0) {
                        if (info.size > 0) {
                            if (h == 0) h = Native.sampleNew(name, rate);
                            ByteBuffer b = outs[oi];
                            b.position(info.offset);
                            b.limit(info.offset + info.size);
                            int samples = info.size / 2;
                            if (pcm.length < samples) pcm = new short[samples];
                            b.order(ByteOrder.LITTLE_ENDIAN).asShortBuffer().get(pcm, 0, samples);
                            if (!Native.sampleAppend(h, pcm, samples / ch, ch)) { dec.releaseOutputBuffer(oi, false); break; }
                        }
                        dec.releaseOutputBuffer(oi, false);
                        if ((info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) break;
                    } else if (oi == MediaCodec.INFO_OUTPUT_BUFFERS_CHANGED) outs = dec.getOutputBuffers();
                    else if (oi == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                        MediaFormat of = dec.getOutputFormat();
                        rate = of.getInteger(MediaFormat.KEY_SAMPLE_RATE);
                        ch = of.getInteger(MediaFormat.KEY_CHANNEL_COUNT);
                    }
                }
                if (h != 0) { ok = Native.sampleFinish(h, mod, slot); h = 0; }
                if (!ok) msg = "nothing decoded";
            } catch (Throwable e) {
                msg = String.valueOf(e.getMessage());
                if (h != 0) Native.sampleDiscard(h);
            } finally {
                try { if (dec != null) { dec.stop(); dec.release(); } } catch (Throwable ignored) {}
                try { if (ex != null) ex.release(); } catch (Throwable ignored) {}
            }
            if (done != null) done.done(ok, msg);
        } }, "tafel-load").start();
    }
}
