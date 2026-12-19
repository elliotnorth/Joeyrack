"""Install the compiled Linux app for this user; no privileges or service changes."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile


def main():
    if sys.platform != 'linux' or os.geteuid() == 0:
        raise SystemExit('Run as the desktop user on Linux.')
    os.umask(0o077)
    source = Path(__file__).resolve().parents[1]
    dest = Path.home() / '.local/opt/joeyrack-desktop'
    apps = Path(os.getenv('XDG_DATA_HOME') or Path.home() / '.local/share') / 'applications'
    entry = apps / 'joeyrack-desktop.desktop'
    if not (source / 'build/JoeyRack').is_file():
        raise SystemExit('Build the release before installing.')
    if dest.exists() and not (dest / '.joeyrack-install').is_file():
        raise SystemExit('Refusing to overwrite a different installation.')
    if entry.exists() and str(dest / 'JoeyRack') not in entry.read_text():
        raise SystemExit('A different application already uses this launcher name.')
    if any(c in str(dest) for c in ('"', '\n', '%', '`', '$', '\\')):
        raise SystemExit('Unsupported installation path.')
    dest.mkdir(mode=0o700, parents=True, exist_ok=True)
    apps.mkdir(parents=True, exist_ok=True)
    template = (source / 'app/joeyrack-owner.desktop.in').read_text()
    text = template.replace('@BINARY@', '"' + str(dest / 'JoeyRack') + '"').replace(
        '@ICON@', str(dest / 'joey.png'))
    with tempfile.TemporaryDirectory(dir=dest) as tmp:
        stage = Path(tmp)
        for name, mode in [('build/JoeyRack', 0o700), ('tools/collect.py', 0o600), ('assets/joey.png', 0o600)]:
            target = stage / Path(name).name
            shutil.copyfile(source / name, target)
            target.chmod(mode)
        launcher = stage / entry.name
        launcher.write_text(text)
        if shutil.which('desktop-file-validate'):
            subprocess.run(['desktop-file-validate', str(launcher)], check=True)
        for name in ('JoeyRack', 'collect.py', 'joey.png'):
            (stage / name).replace(dest / name)
        (dest / '.joeyrack-install').touch()
        launcher.replace(entry)
    print('Installed:', entry)


if __name__ == '__main__':
    main()
