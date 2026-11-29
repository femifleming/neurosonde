#!/usr/bin/env python3
"""Every feature request for Neurosonde and Neurogrande, as a PDF in the manual's look:
docs/requests/requests.md -> docs/requests/Neurosonde-Requests.pdf

  python3 tools/manual/make_requests.py        (needs the `markdown` module and Google Chrome)
"""
import os, subprocess, sys, tempfile
sys.path.insert (0, os.path.dirname (os.path.abspath (__file__)))
import markdown
from make_manual import CSS, FONTS, CHROME, ROOT, github_lists

def main():
    src = os.path.join (ROOT, "docs", "requests", "requests.md")
    body = markdown.markdown (github_lists (open (src, encoding="utf-8").read()), extensions=["tables", "fenced_code"])
    html = "<html><head><meta charset='utf-8'><style>%s</style></head><body>%s</body></html>" % (CSS % {"f": FONTS}, body)
    out = os.path.join (ROOT, "docs", "requests", "Neurosonde-Requests.pdf")
    if os.path.exists (out): os.remove (out)
    with tempfile.TemporaryDirectory() as tmp:
        h = os.path.join (tmp, "requests.html"); open (h, "w", encoding="utf-8").write (html)
        subprocess.run ([CHROME, "--headless", "--disable-gpu", "--no-pdf-header-footer", "--allow-file-access-from-files",
                         "--user-data-dir=" + os.path.join (tmp, "chrome"), "--print-to-pdf=" + out, "file://" + h],
                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if not os.path.exists (out): sys.exit ("no PDF written")
    print (out)

if __name__ == "__main__":
    sys.exit (main())
