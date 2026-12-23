#!/usr/bin/env python3
"""The public copy of a repository: its committed tree less what stays private, audited.

    export.py --profile NAME --out DIR [--rev REV] [--exclude GLOB]... [--scrub FILE]...
              [--dry] [--no-history]

Run from anywhere inside the repository (the private, true copy). It
  1. takes REV's tree (default HEAD; git archive, so no history and nothing uncommitted),
  2. leaves out each --exclude (a tar glob: a path, a folder, tools/t7-*.sh), and always the private
     files the audit knows (CLAUDE.md, .t7-needs, farm scripts, the profile's handoff notes) and
     .gitmodules. AntTools itself (third_party/anttools) stays as a submodule when it is the public
     AntTools (https://github.com/AntAir267/AntTools.git) at a commit that repository has, so the
     public copy builds; the clone's index gets the submodule's commit (commit it there). From any
     other address it is left out, with a note,
  3. rewrites each --scrub file (a text file that is public apart from a few words): the
     maintainer's first name becomes "the maintainer", and lines naming a private folder, one of
     the maintainer's machines or the private setup go (MCLR's suggestion),
  4. audits the staged tree (publish/audit.py with the profile); on a problem it stops here and
     DIR is untouched,
  5. puts the tree into DIR (made if missing), replacing everything there but DIR/.git, so DIR
     can be a clone of the public repository,
  6. if DIR is a git clone, audits again with its history (unless --no-history), and writes its pre-push
     hook (publish/push.py): a push checks every new commit's files, message and addresses, prints the
     full text diff, and goes through once somebody has read it.
It commits and pushes nothing: look at `git -C DIR status` and commit there.
--dry stops after step 4 (the check a toolkit's smoke line runs).

Merged 2026-11-30 from AntiStatic's and AntStation's tools/export_public.sh, AntBox's
tools/public/export.sh and MCLR's tools/export_public.sh (its DESIGN.md scrub). Unlicense.
"""
import os, re, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import audit, profiles, push

PUBLIC_URL = 'https://github.com/AntAir267/AntTools.git'
PUBLIC_ANTTOOLS = re.compile(r'github\.com[:/]AntAir267/AntTools(\.git)?/?$')
FIRST_NAME = re.compile(r'\bA\x6et\b')
PRIVATE_LINE = re.compile(rb'~/Dev[W]ork|' + audit.HOME.pattern)


def git(*a, cwd=None, **kw):
    return subprocess.run(('git',) + a, cwd=cwd, check=True, **kw)


def parse(argv):
    o = dict(profile=None, out=None, rev='HEAD', exclude=[], scrub=[], dry=False, history=True)
    i = 0
    while i < len(argv):
        a = argv[i]
        if a in ('--profile', '--out', '--rev', '--exclude', '--scrub') and i + 1 < len(argv):
            k = a[2:]
            if isinstance(o[k], list):
                o[k].append(argv[i + 1])
            else:
                o[k] = argv[i + 1]
            i += 2; continue
        if a == '--dry':
            o['dry'] = True
        elif a == '--no-history':
            o['history'] = False
        else:
            sys.exit('unknown argument %r\n\n%s' % (a, __doc__))
        i += 1
    if not o['profile'] or (not o['out'] and not o['dry']):
        sys.exit(__doc__)
    return o


def private_line(b):
    """a line --scrub drops: a private folder, one of the machines, the private setup or its games folder"""
    return bool(PRIVATE_LINE.search(b) or audit.PRIVATE_MACHINE.search(b) or audit.PRIVATE_GAMES.search(b)
                or any(re.search(rx, b, re.I) for rx in audit.SETUP_NAMES.values()))


def scrub(path):
    with open(path, encoding='utf-8') as fh:
        lines = fh.readlines()
    kept = [FIRST_NAME.sub('the maintainer', l) for l in lines if not private_line(l.encode())]
    with open(path, 'w', encoding='utf-8') as fh:
        fh.writelines(kept)
    return len(lines) - len(kept)


def stage(root, o, prof, dest):
    """REV's tree into dest, less what stays private; returns the paths left out"""
    excl = list(o['exclude']) + ['.gitmodules']
    mine = os.path.relpath(os.path.dirname(HERE), root)
    if mine != '.' and not mine.startswith('..'):
        excl.append(mine)
    arch = subprocess.run(['git', 'archive', o['rev']], cwd=root, check=True, capture_output=True).stdout
    subprocess.run(['tar', '-x', '-C', dest] + ['--exclude=' + e for e in excl], input=arch, check=True)
    gone = []
    for dirpath, dirs, files in os.walk(dest):
        for f in files:
            rel = os.path.relpath(os.path.join(dirpath, f), dest)
            if audit.PRIVATE_FILES.search(rel) or (prof['private_files'] and prof['private_files'].search(rel)):
                os.remove(os.path.join(dest, rel)); gone.append(rel)
    for dirpath, dirs, files in os.walk(dest, topdown=False):   # folders emptied above
        if dirpath != dest and not os.listdir(dirpath):
            os.rmdir(dirpath)
    for s in o['scrub']:
        p = os.path.join(dest, s)
        if not os.path.isfile(p):
            sys.exit('--scrub %s: not in the tree' % s)
        n = scrub(p)
        print('scrubbed %s (%d lines with private folders dropped)' % (s, n))
    return excl, sorted(gone)


def anttools_link(root, rev, path):
    """the AntTools commit the repository pins at `path`, if that submodule is the public AntTools
    (its public copy then keeps it), else None"""
    if not path or path == '.' or path.startswith('..'):
        return None
    mods = subprocess.run(['git', 'show', '%s:.gitmodules' % rev], cwd=root, capture_output=True).stdout
    if not mods:
        return None
    with tempfile.NamedTemporaryFile('wb', suffix='.gitmodules', delete=False) as fh:
        fh.write(mods)
    try:
        cfg = subprocess.run(['git', 'config', '-f', fh.name, '--get-regexp', r'^submodule\..*\.(path|url)$'],
                             capture_output=True, text=True).stdout
    finally:
        os.unlink(fh.name)
    entries = {}
    for line in cfg.splitlines():
        key, val = line.split(None, 1)
        name, kind = key[len('submodule.'):].rsplit('.', 1)
        entries.setdefault(name, {})[kind] = val.strip()
    url = next((e.get('url', '') for e in entries.values() if e.get('path') == path), '')
    if not PUBLIC_ANTTOOLS.search(url):
        if url:
            print('note: %s is AntTools from %s, not the public repository: left out, so a public copy that '
                  'builds on pad/ or vk/ will not compile (point it at %s)' % (path, url, PUBLIC_URL))
        return None
    tree = subprocess.run(['git', 'ls-tree', rev, path], cwd=root, capture_output=True, text=True).stdout.split()
    return tree[2] if len(tree) >= 3 and tree[0] == '160000' else None


def public_has(sha):
    """is this commit one of the public AntTools repository's tags or branches? (None: can't tell)"""
    r = subprocess.run(['git', 'ls-remote', PUBLIC_URL], capture_output=True, text=True)
    if r.returncode:
        return None
    return any(line.split()[0] == sha for line in r.stdout.splitlines() if line.strip())


def sync(src, out):
    os.makedirs(out, exist_ok=True)
    for e in os.listdir(out):
        if e == '.git':
            continue
        p = os.path.join(out, e)
        shutil.rmtree(p) if os.path.isdir(p) and not os.path.islink(p) else os.remove(p)
    for e in os.listdir(src):
        s, d = os.path.join(src, e), os.path.join(out, e)
        shutil.copytree(s, d, symlinks=True) if os.path.isdir(s) and not os.path.islink(s) else shutil.copy2(s, d, follow_symlinks=False)


def main(argv):
    o = parse(argv)
    prof = profiles.get(o['profile'])
    root = git('rev-parse', '--show-toplevel', capture_output=True, text=True).stdout.strip()
    rev = git('rev-parse', '--short', o['rev'], cwd=root, capture_output=True, text=True).stdout.strip()
    tmp = tempfile.mkdtemp(prefix='anttools-export.')
    mine = os.path.relpath(os.path.dirname(HERE), root)
    link = anttools_link(root, o['rev'], mine)
    try:
        excl, gone = stage(root, o, prof, tmp)
        shown = gone if len(gone) <= 8 else gone[:6] + ['and %d more' % (len(gone) - 6)]
        print('left out: %s' % ', '.join(excl + shown))
        if link:        # the public AntTools stays, as a submodule at the same commit
            with open(os.path.join(tmp, '.gitmodules'), 'w') as fh:
                fh.write('[submodule "%s"]\n\tpath = %s\n\turl = %s\n' % (mine, mine, PUBLIC_URL))
            print('kept: %s, the public AntTools at %s' % (mine, link[:10]))
        public = audit.public_repos(root)
        if public is None:
            sys.exit('cannot list the public repositories (gh): the private-project check needs them; nothing written')
        home = audit.main_checkout(root)
        names = audit.project_names(os.path.dirname(home), [os.path.basename(home)], public, audit.github_owner(root))
        if audit.audit(tmp, audit.with_projects(prof, names)):
            sys.exit('the public tree of %s is not publishable (above); nothing written' % rev)
        if o['dry']:
            print('dry run: %s is publishable' % rev); return
        if link and not public_has(link):
            sys.exit('%s pins AntTools %s, which the public AntTools repository does not have (a private-only '
                     'commit, or no network): pin a public release tag; nothing written' % (mine, link[:10]))
        out = os.path.abspath(os.path.join(root, o['out'])) if not os.path.isabs(o['out']) else o['out']
        if out == root or root.startswith(out + os.sep):
            sys.exit('--out %s would overwrite the repository' % out)
        sync(tmp, out)
        if link:
            os.makedirs(os.path.join(out, mine), exist_ok=True)
            if os.path.isdir(os.path.join(out, '.git')):
                git('update-index', '--add', '--cacheinfo', '160000,%s,%s' % (link, mine), cwd=out)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if o['history'] and os.path.isdir(os.path.join(out, '.git')):
        if audit.audit_history(out, prof, audit.read_allow(out)[0]):
            sys.exit('the public copy\'s history holds something private (above)')
    if os.path.isdir(os.path.join(out, '.git')):
        if push.install(out, o['profile'], home):
            print('pre-push check: in place (publish/push.py)')
        else:
            print('note: %s has a pre-push hook of its own: publish/push.py is not in it, so run it by hand '
                  '(push.py --check) before a push' % out)
    print('exported %s into %s; review and commit there' % (rev, out))


if __name__ == '__main__':
    main(sys.argv[1:])
