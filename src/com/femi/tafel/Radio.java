package com.femi.tafel;

import java.net.URLEncoder;
import java.util.ArrayList;
import org.json.JSONArray;
import org.json.JSONObject;

/** Internet radio: a curated list of stable stations + radio-browser.info search; resolves .m3u/.pls. */
public final class Radio {
    public static ArrayList<String[]> curated() {
        ArrayList<String[]> l = new ArrayList<String[]>();
        String[][] s = {
            { "SomaFM · Drone Zone (ambient)", "http://ice1.somafm.com/dronezone-128-mp3" },
            { "SomaFM · Groove Salad (downtempo)", "http://ice1.somafm.com/groovesalad-128-mp3" },
            { "SomaFM · Deep Space One", "http://ice1.somafm.com/deepspaceone-128-mp3" },
            { "SomaFM · Space Station Soma", "http://ice1.somafm.com/spacestation-128-mp3" },
            { "SomaFM · Fluid (instrumental hip hop)", "http://ice1.somafm.com/fluid-128-mp3" },
            { "SomaFM · Dub Step Beyond", "http://ice1.somafm.com/dubstep-128-mp3" },
            { "SomaFM · Def Con (dark electronic)", "http://ice1.somafm.com/defcon-128-mp3" },
            { "SomaFM · Synphaera (modern electronic)", "http://ice1.somafm.com/synphaera-128-mp3" },
            { "SomaFM · Vaporwaves", "http://ice1.somafm.com/vaporwaves-128-mp3" },
            { "SomaFM · Sonic Universe (jazz)", "http://ice1.somafm.com/sonicuniverse-128-mp3" },
            { "SomaFM · Indie Pop Rocks", "http://ice1.somafm.com/indiepop-128-mp3" },
            { "SomaFM · Secret Agent", "http://ice1.somafm.com/secretagent-128-mp3" },
            { "SomaFM · Lush (vocals)", "http://ice1.somafm.com/lush-128-mp3" },
            { "SomaFM · Underground 80s", "http://ice1.somafm.com/u80s-128-mp3" },
            { "SomaFM · Mission Control (NASA chatter)", "http://ice1.somafm.com/missioncontrol-128-mp3" },
            { "Radio Paradise · main mix", "http://stream.radioparadise.com/mp3-128" },
            { "Radio Paradise · mellow", "http://stream.radioparadise.com/mellow-128" },
            { "NTS 1 (London)", "https://stream-relay-geo.ntslive.net/stream" },
            { "NTS 2 (London)", "https://stream-relay-geo.ntslive.net/stream2" },
            { "dublab (LA)", "https://dublab.out.airtime.pro/dublab_a" },
            { "Red Light Radio archive (Amsterdam) via Intergalactic FM 1", "https://radio.intergalactic.fm/1" },
            { "WFMU (freeform)", "http://stream0.wfmu.org/freeform-128k" },
            { "KEXP 90.3 Seattle", "https://kexp-mp3-128.streamguys1.com/kexp128.mp3" },
            { "BBC Radio 3 (classical)", "http://as-hls-ww-live.akamaized.net/pool_904/live/ww/bbc_radio_three/bbc_radio_three.isml/bbc_radio_three-audio%3d96000.norewind.m3u8" },
        };
        for (String[] x : s) l.add(x);
        return l;
    }

    public static ArrayList<String[]> search(String q) {
        ArrayList<String[]> out = new ArrayList<String[]>();
        try {
            String url = "https://de1.api.radio-browser.info/json/stations/search?limit=60&hidebroken=true&order=clickcount&reverse=true&name=" + URLEncoder.encode(q, "UTF-8");
            JSONArray a = new JSONArray(Net.get(url));
            if (a.length() == 0) {
                url = "https://de1.api.radio-browser.info/json/stations/search?limit=60&hidebroken=true&order=clickcount&reverse=true&tag=" + URLEncoder.encode(q, "UTF-8");
                a = new JSONArray(Net.get(url));
            }
            for (int i = 0; i < a.length(); i++) {
                JSONObject o = a.getJSONObject(i);
                String codec = o.optString("codec", "");
                if (codec.equalsIgnoreCase("AAC+") && false) continue;
                String u = o.optString("url_resolved", o.optString("url"));
                out.add(new String[] { o.optString("name").trim() + "  ·  " + o.optString("countrycode") + " " + codec + " " + o.optInt("bitrate") + "k", u });
            }
        } catch (Exception ignored) {}
        return out;
    }

    /** follow playlist files to the first stream URL */
    public static String resolve(String u) {
        String l = u.toLowerCase();
        try {
            if (l.endsWith(".m3u") || l.endsWith(".pls") || l.contains(".pls?") || l.contains(".m3u?")) {
                String body = Net.get(u);
                for (String line : body.split("\n")) {
                    line = line.trim();
                    if (line.startsWith("File") && line.contains("=")) return line.substring(line.indexOf('=') + 1).trim();
                    if (line.startsWith("http")) return line;
                }
            }
        } catch (Exception ignored) {}
        return u;
    }

    private Radio() {}
}
