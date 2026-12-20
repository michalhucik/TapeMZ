"""Ověří rozložení příruček a skoky na nadpisy ve skrytém prohlížeči Chromium."""
from pathlib import Path
import argparse
import json
import os
import shutil
import subprocess
import tempfile

PAGE = r"""<!doctype html><meta charset="utf-8"><body><pre id="result"></pre><script>
onload = async () => {
    const issues = [];
    let total = 0;
    for (const [lang, html] of Object.entries(PAGES)) {
        const frame = document.createElement("iframe");
        frame.height = 500;
        frame.style.border = "0";
        frame.sandbox = "allow-same-origin";
        const done = new Promise(resolve => frame.onload = resolve);
        frame.srcdoc = html;
        document.body.append(frame);
        await done;
        const doc = frame.contentDocument;
        const root = doc.documentElement;
        if (root.lang !== lang) issues.push("Wrong language: " + lang);
        for (const width of [280, 320, 400, 800, 1280]) {
            frame.width = width;
            const label = lang + " " + width + "px";
            if (root.scrollWidth > root.clientWidth) issues.push(label + " overflow " + root.scrollWidth);
            const links = doc.querySelectorAll("nav a");
            if (links.length !== 14) issues.push(label + " link count " + links.length);
            for (const link of links) {
                const key = link.getAttribute("href");
                const heading = doc.querySelector(key);
                if (!heading || heading.textContent !== link.textContent) {
                    issues.push(label + " missing heading " + key);
                    continue;
                }
                frame.contentWindow.location.hash = key;
                const box = heading.getBoundingClientRect();
                if (!heading.matches(":target") || box.top < -1 || box.bottom > root.clientHeight + 1)
                    issues.push(label + " out of view " + key);
                total++;
            }
        }
        frame.remove();
    }
    document.getElementById("result").textContent = JSON.stringify({total, issues});
}
</script>"""


def browser():
    """Najde Chromium nebo Chrome, přednost má explicitní cesta v CHROME."""
    if os.environ.get("CHROME"):
        return os.environ["CHROME"]
    for name in ("chromium", "chromium-browser", "google-chrome", "chrome"):
        if path := shutil.which(name):
            return path
    if os.name == "nt":
        for var in ("ProgramFiles", "ProgramFiles(x86)", "LOCALAPPDATA"):
            if var in os.environ:
                path = Path(os.environ[var]) / "Google/Chrome/Application/chrome.exe"
                if path.is_file():
                    return path
    raise RuntimeError("Set CHROME to the Chrome or Chromium executable")


def main():
    """Načte jen místní příručky a spustí je s vlastním dočasným profilem."""
    parser = argparse.ArgumentParser(description="Check manual layout and section links in Chromium")
    parser.add_argument("build", type=Path)
    args = parser.parse_args()
    pages = {}
    for lang in "en cs de es fr it ja nl pl sk uk".split():
        folder = "cz" if lang == "cs" else lang
        pages[lang] = (args.build / "docs" / folder / "guide.html").read_text(encoding="utf-8")
    with tempfile.TemporaryDirectory(prefix="TapeMZ-manual-") as tmp:
        path = Path(tmp).resolve()
        source = path / "check.html"
        source.write_text(PAGE.replace("PAGES", json.dumps(pages).replace("<", r"\u003c")), encoding="utf-8")
        check = subprocess.run([browser(), "--headless", "--disable-gpu", "--disable-extensions",
                                "--disable-background-networking", "--no-first-run",
                                f"--user-data-dir={path / 'profile'}", "--virtual-time-budget=9000",
                                "--dump-dom", source.as_uri()], capture_output=True, timeout=60,
                               creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        result = check.stdout.decode("utf-8").partition('<pre id="result">')[2].partition("</pre>")[0]
        if check.returncode or not result:
            raise RuntimeError("Manual check failed: " + check.stderr.decode("utf-8", errors="replace"))
        if json.loads(result) != {"total": 770, "issues": []}:
            raise ValueError(result)
    print("Manual layout verified: 11 languages, 5 widths, 770 section links")


if __name__ == "__main__":
    main()
