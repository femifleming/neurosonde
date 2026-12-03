#!/usr/bin/env python3
"""Generate Source/words/LexiconData.h from tools/words/lexicon*.txt.

Source syntax (one statement per line, '#' starts a comment):
  =field  spec                 define a semantic field: sparse tags "axis+.5 engine+.3 option+.2"
  field: w1 w2 w3 ...          every listed word belongs to `field` (also "field*0.5:" for half weight)
  w=f1/f2/tag+.3 w2=f3 ...     per-word assignment, several per line: fields joined by '/', direct tags allowed
  a b c -> target              aliases (typos, spellings) that mean exactly what `target` means

A word may appear in many statements: its fields accumulate (C++ sums them, divides by the root of the
summed squared weights, and adds direct tags on top). Run:  python3 tools/words/gen.py
"""
import glob, os, re, sys

HERE = os.path.dirname (os.path.abspath (__file__))
ROOT = os.path.dirname (os.path.dirname (HERE))
OUT = os.path.join (ROOT, "Source", "words", "LexiconData.h")

AXES = "bright warm dense motion rough wide wet dream heavy loud fast chaos repeat machine organic human metal glass wood stone noise air fire far memory tension joy sleep glitch pulse drone swirl rise spirit side".split()
ENGINES = "harmonic phantom partials grains mosaic eartones strings voice gendy table tape modal membrane fm bowed scanned pulsar swarm tract reed flute resonators lorenz chua rossler psola dictionary fof glissons trainlets grainlets wavesets reversequell".split()   # (the order of words/Lexicon.h engineTag)
OPTS = "stack morph merge imprint hand network stars lfo gru reservoir both point ring path latent timbre chroma loudness input netpitch autopilot".split()
TAGS = set (AXES + ENGINES + OPTS)
TAG_RE = re.compile (r"^([a-z]+)([+-](?:\d*\.\d+|\d+))$")

def stopwords():
    src = open (os.path.join (ROOT, "Source", "words", "Lexicon.h")).read()
    m = re.search (r"isStopWord.*?\{(.*?)\};", src, re.S)
    return set (re.findall (r'"([^"]+)"', m.group (1))) if m else set()

def main():
    fields, order = {}, []
    words = {}      # word -> list of spec tokens
    worder = []
    aliases = []
    errors = []
    files = sorted (glob.glob (os.path.join (HERE, "lexicon*.txt")))
    def add (w, tok, where):
        w = w.strip().lower()
        if not w: return
        if not re.match (r"^[a-z][a-z']*$", w): errors.append (f"{where}: bad headword '{w}'"); return
        if w not in words: words[w] = []; worder.append (w)
        if tok not in words[w]: words[w].append (tok)
    pending = []
    for fn in files:
        for ln, line in enumerate (open (fn), 1):
            where = f"{os.path.basename (fn)}:{ln}"
            line = line.split ("#", 1)[0].strip()
            if not line: continue
            if line.startswith ("="):
                name, _, spec = line[1:].partition (" ")
                name = name.strip()
                if name in fields: errors.append (f"{where}: field '{name}' defined twice")
                spec = " ".join (spec.replace ("|", " ").split())
                for t in spec.split():
                    m = TAG_RE.match (t)
                    if not m or m.group (1) not in TAGS: errors.append (f"{where}: bad tag '{t}' in field {name}")
                fields[name] = spec; order.append (name)
            elif "->" in line:
                left, target = line.split ("->")
                for a in left.split(): aliases.append ((a.strip().lower(), target.strip().lower(), where))
            elif re.match (r"^[a-z_]+(\*[0-9.]+)?:", line):
                head, _, rest = line.partition (":")
                for w in rest.split(): pending.append ((w, head, where))
            else:
                for item in line.split():
                    if "=" not in item: errors.append (f"{where}: can't parse '{item}'"); continue
                    w, spec = item.split ("=", 1)
                    for piece in spec.split ("/"):
                        if piece: pending.append ((w, piece, where))
    for a in AXES:   # every axis is also a one-tag field ("warm" = warm+1)
        if a not in fields: fields[a] = f"{a}+1"; order.append (a)
    for w, tok, where in pending:
        m = TAG_RE.match (tok)
        if m:
            if m.group (1) not in TAGS: errors.append (f"{where}: bad tag '{tok}' for '{w}'"); continue
        else:
            base = tok.split ("*")[0]
            if base not in fields: errors.append (f"{where}: unknown field '{base}' for '{w}'"); continue
        add (w, tok, where)
    stops = stopwords()
    for w in words:
        if w in stops: print (f"note: '{w}' is a stop word in Lexicon.h (entry never used)", file = sys.stderr)
    for a, t, where in aliases:
        if t not in words: errors.append (f"{where}: alias target '{t}' missing")
    used = set (tok.split ("*")[0] for toks in words.values() for tok in toks)
    for f in order:
        if f not in used: print (f"note: field '{f}' has no words", file = sys.stderr)
    if errors:
        print ("\n".join (errors), file = sys.stderr); sys.exit (1)
    out = []
    out.append ("#pragma once\n// GENERATED by tools/words/gen.py from tools/words/lexicon*.txt — do not edit by hand.\n")
    out.append (f"// {len (fields)} fields, {len (words)} headwords, {len (aliases)} aliases\n")
    out.append ("namespace ns::words::data\n{\nstruct Field { const char* name; const char* spec; };\nstruct Word { const char* word; const char* spec; };\nstruct Alias { const char* word; const char* target; };\n\n")
    out.append ("inline constexpr Field kFields[] = {\n")
    for f in order: out.append (f'    {{ "{f}", "{fields[f]}" }},\n')
    out.append ("};\n\ninline constexpr Word kWords[] = {\n")
    for w in sorted (words): out.append (f'    {{ "{w}", "{" ".join (words[w])}" }},\n')
    out.append ("};\n\ninline constexpr Alias kAliases[] = {\n")
    seen = set()
    for a, t, _ in aliases:
        if a in seen or a in words: continue
        seen.add (a); out.append (f'    {{ "{a}", "{t}" }},\n')
    if not seen: out.append ('    { "", "" },\n')
    out.append ("};\n} // namespace ns::words::data\n")
    open (OUT, "w").write ("".join (out))
    print (f"{len (fields)} fields, {len (words)} words, {len (seen)} aliases -> {os.path.relpath (OUT, ROOT)}")

if __name__ == "__main__":
    main()
