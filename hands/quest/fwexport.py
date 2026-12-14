"""The two files extract.py needs, read from a Quest 3 firmware export instead of a Quest (research, README.md).

questota.py reads full update ZIPs. For a runtime ZIP or folder, look for the files under
/odm/etc/handtracking/runtime or by name. Only fixed names are written, and extract.py verifies both
complete files by SHA-256. Folder entries must be plain files. ZIP paths may use Windows backslashes.
"""
import errno
import io
import lzma
import os
import stat
import zipfile
import zlib

MAX_BYTES = 64 << 20     # neither file is near it (5 MB and 0.2 MB): an entry bigger than this isn't one of them
MAX_ENTRIES = 100_000    # files looked at in a folder before giving up (a home folder picked by mistake)
CHUNK = 1 << 20


class ExportError(Exception):
    pass


def pick(paths, name, suffix):
    """The one path of PATHS (/-separated, relative to the export) for file NAME: the one ending in SUFFIX (its
    place under the runtime folder, as dpe/DPEV32MG.ptez), else the one named NAME anywhere."""
    exact = [p for p in paths if p == suffix or p.endswith('/' + suffix)]
    loose = [p for p in paths if p.rsplit('/', 1)[-1] == name]
    for found in (exact, loose):
        if len(found) == 1:
            return found[0]
        if found:
            raise ExportError(f'the export has more than one {name} ({found[0]}, {found[1]}): pick the Quest 3\'s '
                              'hand tracking runtime folder itself, or a .zip of it')
    raise ExportError(f"the export has no {suffix}: pick a .zip or folder of the Quest 3's hand tracking "
                      'runtime folder (/odm/etc/handtracking/runtime)')


def _copy(src, out, what):
    """Copies the open file SRC to the new file OUT (0600), stopping past MAX_BYTES."""
    fd = os.open(out, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    total = 0
    try:
        with os.fdopen(fd, 'wb') as f:
            while chunk := src.read(CHUNK):
                total += len(chunk)
                if total > MAX_BYTES:
                    raise ExportError(f'{what} in the export is bigger than any hand model file')
                f.write(chunk)
    except BaseException:
        os.unlink(out)
        raise


def _open_plain(path, what):
    """PATH opened for reading, if it's a plain file and not a symlink (O_NONBLOCK: a pipe doesn't wait)."""
    try:
        fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    except OSError as e:
        why = 'it is a link, not a file' if e.errno == errno.ELOOP else e.strerror
        raise ExportError(f"couldn't read {what} in the export: {why}") from None
    st = os.fstat(fd)
    if not stat.S_ISREG(st.st_mode):
        os.close(fd)
        raise ExportError(f"{what} in the export isn't a plain file: pick the Quest 3's hand tracking runtime folder "
                          'itself, or a .zip of it')
    if st.st_size > MAX_BYTES:
        os.close(fd)
        raise ExportError(f'{what} in the export is bigger than any hand model file')
    os.set_blocking(fd, True)
    return os.fdopen(fd, 'rb')


def _folder_files(root):
    found = []
    for here, dirs, files in os.walk(root):   # (not into symlinked folders)
        dirs.sort()
        rel = os.path.relpath(here, root)
        for n in sorted(files):
            found.append(n if rel == '.' else f"{rel.replace(os.sep, '/')}/{n}")
            if len(found) > MAX_ENTRIES:
                raise ExportError(f'{root} holds more than {MAX_ENTRIES} files: pick the export itself')
    return found


def _update(archive, payload, dest):
    import questota
    try:
        for name, data in questota.files(archive, payload):
            _copy(io.BytesIO(data), os.path.join(dest, name), name)
    except IndexError:
        raise ExportError('truncated Quest 3 update manifest') from None
    except ValueError as e:
        raise ExportError(f"couldn't read the Quest 3 firmware ZIP: {e}") from None


def take(src, dest, wanted):
    """Copies each file of WANTED ({name: suffix}) out of the export SRC (a .zip or a folder) into the folder DEST,
    as DEST/name. Raises ExportError when SRC isn't one, or a file is missing, doubled or too big."""
    if os.path.isdir(src):
        paths = _folder_files(src)
        for name, suffix in wanted.items():
            path = pick(paths, name, suffix)
            with _open_plain(os.path.join(src, path), path) as f:
                _copy(f, os.path.join(dest, name), path)
        return
    if not os.path.exists(src):
        raise ExportError(f'{src} is not there (or this user cannot see it)')
    if not os.path.isfile(src) or not zipfile.is_zipfile(src):   # (not a pipe: it would never end)
        raise ExportError(f"{os.path.basename(src)} isn't a .zip or a folder: pick the Quest 3's hand tracking "
                          'runtime folder, or a .zip of it')
    try:
        with zipfile.ZipFile(src) as z:
            infos = [i for i in z.infolist() if not i.is_dir()]
            if len(infos) > MAX_ENTRIES:
                raise ExportError(f'{os.path.basename(src)} holds more than {MAX_ENTRIES} files: pick the export itself')
            # every entry by its /-separated name, a name twice kept twice (pick() refuses it)
            paths = [i.filename.replace('\\', '/') for i in infos]
            if 'payload.bin' in paths:
                if paths.count('payload.bin') != 1:
                    raise ExportError('more than one payload.bin in the firmware ZIP')
                return _update(z, infos[paths.index('payload.bin')], dest)
            for name, suffix in wanted.items():
                info = infos[paths.index(pick(paths, name, suffix))]
                if info.file_size > MAX_BYTES:
                    raise ExportError(f'{info.filename} in the export is bigger than any hand model file')
                with z.open(info) as f:
                    _copy(f, os.path.join(dest, name), info.filename)
    except (zipfile.BadZipFile, NotImplementedError, RuntimeError, zlib.error, lzma.LZMAError, EOFError,
            OSError) as e:   # (damaged, encrypted; bzip2's damage and a cut-short zip are OSErrors)
        raise ExportError(f"couldn't read {os.path.basename(src)}: {e}") from None

