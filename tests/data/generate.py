"""Create small synthetic DjVu fixtures using DjVuLibre tools (no third-party documents)."""
import argparse
from pathlib import Path
import subprocess
import shutil
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--tools", type=Path, help="Directory containing cjb2, djvm, djvmcvt and djvused")
args = parser.parse_args()
destination = Path(__file__).resolve().parent


def run(tool, *arguments):
    executable = str(args.tools.resolve() / tool) if args.tools else tool
    subprocess.run([executable, *map(str, arguments)], check=True)


with tempfile.TemporaryDirectory() as temporary:
    work = Path(temporary)
    for number, width, height in ((1, 64, 32), (2, 32, 64)):
        bitmap = work / f"page{number}.pbm"
        # Black upper half, white lower half. cjb2 performs lossless encoding.
        half_size = width // 8 * (height // 2)
        bitmap.write_bytes(f"P4\n{width} {height}\n".encode() + b"\xff" * half_size + bytes(half_size))
        page = destination / f"page{number}.djvu"
        run("cjb2", "-dpi", "300", bitmap, page)
        text = "First page: café 日本" if number == 1 else "Second page: final line"
        script = work / "edit.sed"
        script.write_text(
            f'select 1\nset-txt\n(page 0 0 {width} {height} "{text}")\n.\n'
            'set-ant\n(metadata (title "Test document") (author "Zoë") (subject "DjVu fixture"))\n.\nsave\n',
            encoding="utf-8",
        )
        run("djvused", page, "-f", script)
    run("djvm", "-c", destination / "sample.djvm", destination / "page1.djvu", destination / "page2.djvu")
    indirect = destination / "indirect"
    indirect.mkdir(exist_ok=True)
    run("djvmcvt", "-i", destination / "sample.djvm", indirect, "index.djvm")
    run("cjb2", bitmap, destination / "no-text.djvu")
    shared = destination / "shared.djvm"
    shutil.copyfile(destination / "sample.djvm", shared)
    script.write_text('create-shared-ant\nset-ant\n(metadata (Title "Shared title"))\n.\nsave\n', encoding="utf-8")
    run("djvused", shared, "-f", script)
    # A text layer and a title that are not UTF-8: the bytes go in as they are (octal escapes), with a
    # byte that begins nothing, a control character and a valid two-byte character.
    damaged = destination / "bad-utf8.djvu"
    run("cjb2", "-dpi", "300", bitmap, damaged)
    script.write_bytes(
        b'select 1\nset-txt\n(page 0 0 32 64 "bad \\377byte \\001caf\\303\\251")\n.\n'
        b'set-ant\n(metadata (title "Bad \\377title \\303\\251"))\n.\nsave\n')
    run("djvused", damaged, "-f", script)
    rotated = destination / "rotated.djvu"
    shutil.copyfile(destination / "page1.djvu", rotated)
    run("djvused", rotated, "-e", "select 1; set-rotation 1; save")
