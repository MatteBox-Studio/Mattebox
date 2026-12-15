"""Export the current template source into a new product directory."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[2]


def export(destination, product):
    if not re.fullmatch(r'[A-Za-z][A-Za-z0-9_-]{0,54}', product):
        raise ValueError('Use a product ID of up to 55 letters, digits, underscores or hyphens')
    destination = Path(destination).resolve()
    if destination.exists() or ROOT == destination or ROOT in destination.parents:
        raise ValueError('Choose a new directory outside the template repository')
    with tempfile.TemporaryDirectory(dir=destination.parent) as temporary:
        temporary = Path(temporary)
        archive = temporary / 'source.zip'
        project = temporary / 'project'
        git = ['git', '-C', str(ROOT)]
        environment = dict(os.environ, GIT_INDEX_FILE=str(temporary / 'export.index'))
        subprocess.run(git + ['read-tree', 'HEAD'], env=environment, check=True)
        subprocess.run(git + ['-c', 'core.safecrlf=false', 'add', '-A'],
                       env=environment, check=True, stdout=subprocess.DEVNULL,
                       stderr=subprocess.PIPE)
        tree = subprocess.check_output(git + ['write-tree'], env=environment, text=True).strip()
        subprocess.run(git + ['archive', '--format=zip', '-o', str(archive), tree], check=True)
        with zipfile.ZipFile(archive) as source:
            source.extractall(project)
            # Git's clean filters and autocrlf can change bytes when adding the
            # working tree to the temporary index. The archive decides which
            # files are exported; restore each regular file from that same
            # working tree so frozen dependency hashes remain valid.
            snapshots = []
            for entry in source.infolist():
                if entry.is_dir():
                    continue
                relative = Path(entry.filename)
                original = ROOT / relative
                if any((ROOT.joinpath(*relative.parts[:index])).is_symlink()
                       for index in range(1, len(relative.parts) + 1)):
                    raise RuntimeError('Export refuses symbolic links: ' + entry.filename)
                if not original.is_file() or ROOT not in original.resolve().parents:
                    raise RuntimeError('Export source is unavailable or outside the repository: ' + entry.filename)
                before = original.stat()
                shutil.copyfile(original, project / relative)
                after = original.stat()
                signature = lambda info: (info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns, info.st_ctime_ns)
                if signature(before) != signature(after):
                    raise RuntimeError('Export source changed while copying: ' + entry.filename)
                snapshots.append((original, signature(after)))
            for original, expected in snapshots:
                if signature(original.stat()) != expected:
                    raise RuntimeError('Export source changed during export: ' + str(original))
        config = project / 'dev/config/application.json'
        identity = json.loads(config.read_text(encoding='utf-8'))
        if identity['product'].casefold() == product.casefold():
            raise ValueError('Choose a distinct product ID')
        old_product = identity['product']
        identity.update(product=product, manifest_url='', public_key_der_base64='')
        if 'short_name' in identity:identity['short_name']=product
        config.write_text(json.dumps(identity, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
        readme = project / 'README.md'
        if readme.is_file():
            readme.write_text(readme.read_text(encoding='utf-8').replace(old_product, product), encoding='utf-8', newline='')
        subprocess.run(['git', 'init', '-b', 'main', str(project)], check=True)
        project.rename(destination)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('destination', type=Path)
    parser.add_argument('--product', required=True)
    args = parser.parse_args()
    export(args.destination, args.product)
