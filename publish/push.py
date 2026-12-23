#!/usr/bin/env python3
"""Checks what a push would make public, before it goes: every commit the remote doesn't have yet.

    push.py --install REPO --profile NAME [--project DIR]     write REPO's pre-push hook
    push.py --check REPO --profile NAME [--project DIR]       the same check by hand (HEAD and the tags;
                                                              nothing is pushed)

export.py installs the hook in the public clone it fills; a repository pushed to directly, with no export,
installs it itself. The hook then
  1. runs publish/audit.py's checks on every file each unpushed commit adds or changes (a private line added in
     one commit and taken out in the next is published all the same), on every commit and tag message, and on
     the author and committer addresses,
  2. prints the full text diff and the messages, and stops: pattern checks miss things, so somebody reads it.
     The same push goes through with ANT_PUSH_READ=<the code it prints>, a code for exactly those commits.
     A long diff (over 3000 lines) is printed for its prose files, and is whole in REPO/.git/push-diff.txt.
Needs git 2.41 or newer. --project is the private project the repository is the public copy of (its neighbours' folder names are looked
for); without it, REPO itself. A hook of somebody else's is never replaced. Unlicense.
"""
import hashlib, os, re, shlex, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import audit, profiles

MARK = '# AntTools publish/push.py'
LONG = 3000
PROSE = ('.md', '.txt', '.rst', '.json', '.toml', '.yml', '.yaml')
# (not the hook's caller's GIT_DIR and the like, only how to sign in; and the real objects, which is what a push
#  sends, not local replacements)
SIGN_IN = ('GIT_SSH', 'GIT_SSH_COMMAND', 'GIT_SSH_VARIANT', 'GIT_ASKPASS', 'GIT_TERMINAL_PROMPT')
ENV = dict({k: v for k, v in os.environ.items() if not k.startswith('GIT_') or k in SIGN_IN}, GIT_NO_REPLACE_OBJECTS='1')


def git(repo, *a, **kw):
    return subprocess.run(('git', '-C', repo) + a, check=True, capture_output=True, env=ENV, **kw).stdout


def git_dir(repo):
    return os.path.realpath(os.path.join(repo, git(repo, 'rev-parse', '--git-common-dir', text=True).strip()))


def hook_path(repo):
    p = git(repo, 'rev-parse', '--git-path', 'hooks/pre-push', text=True).strip()
    return os.path.join(repo, p)


def install(repo, profile, project=None):
    """write the hook; False if the repository has a pre-push hook of its own, or keeps its hooks outside .git
    (core.hooksPath: a folder of the tree would publish this file, which names this PC's folders)"""
    p = hook_path(repo)
    if not os.path.realpath(os.path.dirname(p)).startswith(git_dir(repo) + os.sep):
        return False
    if os.path.lexists(p):
        with open(p, errors='replace') as fh:
            if MARK not in fh.read():
                return False
    os.makedirs(os.path.dirname(p), exist_ok=True)
    args = [sys.executable, '-I', os.path.join(HERE, 'push.py'), '--hook', os.path.abspath(repo), '--profile', profile]
    if project:
        args += ['--project', os.path.abspath(project)]
    tmp = p + '.new'
    with open(tmp, 'w') as fh:
        fh.write('#!/bin/sh\n%s: what this push makes public, checked and shown first\nexec %s "$@"\n'
                 % (MARK, ' '.join(shlex.quote(a) for a in args)))
    os.chmod(tmp, 0o755)
    os.replace(tmp, p)
    return True


def advertised(repo, url):
    """the ids the push's own destination has now. Not refs/remotes: those hold other remotes' commits (a
    private one's) and what this one had once. Commits it has that aren't here are fetched (no ref is made), so
    that what it published long ago isn't taken for new"""
    rules = subprocess.run(('git', '-C', repo, 'config', '--get-regexp', r'^url\..*\.(push)?insteadof$'),
                           capture_output=True, text=True, env=ENV).stdout
    if any(url.startswith(l.split(None, 1)[1]) for l in rules.splitlines() if ' ' in l):
        sys.exit('git config url.*.insteadOf would send the question about %s elsewhere: not pushed' % url)
    r = subprocess.run(('git', '-C', repo, 'ls-remote', '--', url), capture_output=True, text=True, env=ENV)
    if r.returncode:
        sys.exit('cannot ask %s what it has: %s; not pushed' % (url, r.stderr.strip()[-200:]))
    refs = [l.split() for l in r.stdout.splitlines() if l.strip()]
    lack = [ref for oid, ref in refs if ref.startswith(('refs/heads/', 'refs/tags/')) and not ref.endswith('^{}') and
            subprocess.run(('git', '-C', repo, 'cat-file', '-e', oid), capture_output=True, env=ENV).returncode]
    if lack:                                           # (if it fails, more is checked, not less)
        subprocess.run(('git', '-C', repo, 'fetch', '-q', '--no-tags', '--no-write-fetch-head', '--refmap=', url, *lack),
                       capture_output=True, env=ENV)
    return [oid for oid, ref in refs]


def unwrap(repo, oid):
    """(commit, tag ids) of a pushed id: tags of tags opened too. A tag of a file or a folder is refused"""
    tags = []
    while True:
        kind = git(repo, 'cat-file', '-t', oid, text=True).strip()
        if kind == 'commit':
            return oid, tags
        if kind != 'tag':
            sys.exit('push check: %s is a %s, not a commit: not pushed' % (oid[:10], kind))
        tags.append(oid)
        oid = git(repo, 'cat-file', 'tag', oid, text=True).split('\n', 1)[0].split()[1]


def new_commits(repo, tips, known):
    """the commits the remote lacks, oldest first: reachable from tips, not from what it has (known)"""
    have = [k for k in known if subprocess.run(('git', '-C', repo, 'cat-file', '-e', k + '^{commit}'),
                                               capture_output=True, env=ENV).returncode == 0]
    return git(repo, 'rev-list', '--reverse', '--topo-order', *tips, '--not', *have, '--', text=True).split()


def changed(repo, commit):
    """(path, blob) of every file the commit adds or changes, against each parent (all of a first commit's)"""
    out = git(repo, 'diff-tree', '-r', '-m', '--root', '--no-commit-id', '--no-renames', '-z', commit)
    f = out.split(b'\0')
    for head, path in zip(f[::2], f[1::2]):
        mode, blob = head.split()[1:4:2]
        if mode != b'000000' and mode != b'160000':
            yield path.decode(errors='replace'), blob.decode()


def check_object(repo, kind, oid, prof):
    """a commit's or tag's own text, raw: its message, the messages of tags merged into it, every name and
    address (git log's formats can hide some). As strict as a document at the top of the tree"""
    raw = git(repo, 'cat-file', kind, oid)
    raw = re.sub(rb'(?m)^ ?-----BEGIN [A-Z ]+-----\n(?:.*\n)*?^ ?-----END [A-Z ]+-----\n?', b'', raw)
    head, _, body = raw.partition(b'\n\n')
    text = b'\n'.join(l for l in head.split(b'\n') if not re.match(rb' ?(?:mergetag )?(?:tree|parent|object|gpgsig)\b', l))
    label = "%s %s's text" % (kind, oid[:10])
    bad = ['%s: %s' % (label, x) for x in audit.check('MESSAGE.md', text + b'\n\n' + body, prof)[0]]
    if audit.PERSONAL_MAIL.search(text):
        bad.append('%s: a personal address as its author, committer or tagger' % label)
    return bad


def check(repo, commits, tags, prof, out=print):
    """number of problems in the commits (files, messages, addresses) and the tag messages"""
    allow, abad = audit.read_allow(repo)
    bad, seen = list(abad), set()
    for c in commits:
        short = c[:10]
        for path, blob in changed(repo, c):
            if (path, blob) in seen:
                continue
            seen.add((path, blob))
            data = git(repo, 'cat-file', 'blob', blob)
            b, _ = audit.apply_allow(path, audit.check(path, data, prof)[0], allow)
            bad += ['%s (commit %s): %s' % (path, short, x) for x in b]
        bad += check_object(repo, 'commit', c, prof)
    for t in tags:
        bad += check_object(repo, 'tag', t, prof)
    for x in bad:
        out('NOT PUBLISHABLE  %s' % x)
    return len(bad)


def show(repo, commits, tags, out=print):
    """the messages and the full text diff, commit by commit (what the public will be able to read)"""
    parts, prose = [], []
    empty = git(repo, 'hash-object', '-t', 'tree', '--stdin', input=b'').decode().strip()   # (no .gitattributes: a
    #  "-diff" there would show a text file as "binary files differ")
    for c in commits:
        head = git(repo, 'log', '-1', '--no-show-signature', '--format=commit %H%nAuthor: %an <%ae>%n%n%w(0,4,4)%B', c).decode(errors='replace')
        a = ('-c', 'log.showRoot=true', '--attr-source=' + empty, 'show', '--format=', '--no-show-signature', '--no-ext-diff', '--no-textconv', '--no-color', '--no-renames', '-m', '--first-parent', c)
        parts += [head, git(repo, *a).decode(errors='replace')]
        prose += [head, git(repo, *a, '--stat=150').decode(errors='replace'),
                  git(repo, *a, '--', *(':(glob,icase)**/*' + e for e in PROSE)).decode(errors='replace')]
    parts += ['tag %s\n%s' % (t, git(repo, 'cat-file', 'tag', t).decode(errors='replace')) for t in tags]
    text = '\n'.join(parts)
    where = os.path.join(repo, git(repo, 'rev-parse', '--git-path', 'push-diff.txt', text=True).strip())
    with open(where, 'w') as fh:
        fh.write(text)
    n = text.count('\n')
    if n > LONG:
        out('\n'.join(prose))
        out('-- %d lines in all: above, the file list and the prose files. Read the rest in %s' % (n, where))
    else:
        out(text)
    return where


def load_profile(profile, repo, project, said=()):
    root = audit.main_checkout(project or repo)
    public = audit.public_repos(root)
    if public is None:
        sys.exit('cannot list the public repositories (gh): the private-project check needs them; not pushed')
    names = audit.project_names(os.path.dirname(root), [os.path.basename(root)] + list(said), public, audit.github_owner(root))
    return audit.with_projects(profiles.get(profile), names)


def options(argv):
    o, rest, i = {}, [], 0
    while i < len(argv):
        if argv[i] in ('--install', '--check', '--hook', '--profile', '--project') and i + 1 < len(argv):
            o[argv[i][2:]] = argv[i + 1]
            i += 1
        else:
            rest.append(argv[i])
        i += 1
    modes = [m for m in ('install', 'check', 'hook') if m in o]
    if len(modes) != 1 or 'profile' not in o or len(rest) != (2 if modes == ['hook'] else 0):
        sys.exit(__doc__)
    if rest:                                           # (git gives a hook the remote's name and address)
        o['url'] = rest[1]
    return modes[0], o


def main(argv, stdin=None):
    mode, o = options(argv)
    repo = o[mode]
    if mode == 'install':
        profiles.get(o['profile'])
        if not install(repo, o['profile'], o.get('project')):
            sys.exit('%s has a pre-push hook of its own: not replaced' % repo)
        print('installed: %s' % hook_path(repo))
        return
    tips, tags = [], []
    if mode == 'check':
        ids = ['HEAD^{commit}'] + git(repo, 'for-each-ref', '--format=%(objectname)', 'refs/tags', text=True).split()
        url = git(repo, 'remote', 'get-url', '--push', 'origin', text=True).strip()
    else:
        ids, url, refs = [], o['url'], []
        top = subprocess.run(('git', 'rev-parse', '--show-toplevel'), capture_output=True, text=True, env=ENV).stdout.strip()
        if top and git_dir(top) == git_dir(repo):      # (a worktree pushing: a relative address is from there)
            repo = top
        for line in (stdin or sys.stdin):              # (git: local ref, local id, remote ref, remote id)
            f = line.rstrip('\n').rsplit(' ', 3)       # (the local ref can be an expression with spaces)
            if len(f) != 4 or not all(set(x) <= set('0123456789abcdef') and len(x) >= 40 for x in (f[1], f[3])):
                sys.exit('push check: cannot read %r from git: not pushed' % line)
            if set(f[1]) != {'0'}:                     # (a deletion publishes nothing)
                ids.append(f[1])
                refs.append(f[2])
    if not ids:
        return
    if os.path.isfile(os.path.join(git_dir(repo), 'info', 'attributes')):
        sys.exit('%s/info/attributes could hide text files from the diff: move it away; not pushed' % git_dir(repo))
    prof = load_profile(o['profile'], repo, o.get('project'))
    named = [x for r in (refs if mode == 'hook' else []) for x in audit.check('REF.md', r.encode(), prof)[0]]
    if named:                                          # (a branch or tag name is public too, even on an old commit)
        sys.exit('NOT PUBLISHABLE  a branch or tag name: %s; not pushed' % '; '.join(named))
    known = advertised(repo, url)
    for x in ids:
        c, t = unwrap(repo, git(repo, 'rev-parse', '--verify', x, text=True).strip())
        tips.append(c)
        tags += [y for y in t if y not in known and y not in tags]
    commits = new_commits(repo, tips, known)
    if not commits and not tags:
        return
    bad = check(repo, commits, tags, prof)
    if bad:
        sys.exit('push check: %d problems in %d commits: not pushed' % (bad, len(commits)))
    code = hashlib.sha256('\n'.join(commits + sorted(tags)).encode()).hexdigest()[:10]
    if mode == 'hook' and os.environ.get('ANT_PUSH_READ') == code:
        print('push check: %d commits clean, their diff read' % len(commits))
        return
    show(repo, commits, tags)
    print('push check: %d commits clean by the patterns, which miss things: read the diff above.' % len(commits))
    if mode == 'hook':
        sys.exit('Not pushed yet. If nothing in it is private, push again with ANT_PUSH_READ=%s' % code)


if __name__ == '__main__':
    main(sys.argv[1:])
