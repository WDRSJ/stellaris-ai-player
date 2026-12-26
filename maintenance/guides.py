"""Print the checked-in bilingual guides using an isolated headless browser."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def browser():
    paths = [os.environ.get("CHROME_BIN"), shutil.which("chrome"), shutil.which("msedge")]
    for key in ("PROGRAMFILES", "PROGRAMFILES(X86)", "LOCALAPPDATA"):
        parent = os.environ.get(key)
        if parent:
            paths += [Path(parent) / "Google/Chrome/Application/chrome.exe",
                      Path(parent) / "Microsoft/Edge/Application/msedge.exe"]
    for name in paths:
        if name and Path(name).is_file():
            return str(name)
    raise SystemExit("Install Chrome or Edge, or use CHROME_BIN for headless PDF printing.")


def export(folder, version):
    renderer = browser()
    for lang, tag, quick in (("zh-CN","zh-CN","MCP-Quickstart.md"), ("en","EN","MCP-Quickstart-EN.md")):
        pdf = folder / f"Stellaris-AI-Player-v{version}-Guide-{tag}.pdf"
        source = ROOT / "docs" / f"Player-Guide.{lang}.html"
        with tempfile.TemporaryDirectory(prefix="guide-",dir=folder) as temp:
            command = [renderer, "--headless=new", "--disable-extensions", "--disable-background-networking",
                       "--no-default-browser-check", "--no-first-run", "--disable-gpu", "--no-pdf-header-footer",
                       "--user-data-dir="+temp, "--print-to-pdf="+str(pdf), source.as_uri()]
            completed = subprocess.run(command,capture_output=True,timeout=90,
                                       creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0))
            if completed.returncode or not pdf.is_file() or pdf.stat().st_size < 10000:
                raise RuntimeError(f"Could not print {source.name}: "+completed.stderr.decode("utf-8","replace")[-360:])
            with pdf.open("rb") as stream:
                if stream.read(5) != b"%PDF-":
                    raise ValueError(f"Invalid PDF: {pdf.name}")
        shutil.copyfile(ROOT / "docs" / quick, folder / quick)
