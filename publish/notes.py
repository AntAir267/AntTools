#!/usr/bin/env python3
"""A release page is published too: its title, notes and file names, checked like a document in the tree.

    notes.py --profile NAME [--project DIR] --title TEXT FILE     a draft, before `gh release create` or `edit`
    notes.py --profile NAME [--project DIR] --published OWNER/REPO    every release page that is up now (gh)

Exit 1 lists what may not be published. Patterns miss things: read the notes as a stranger would.
--project is the private project (its neighbours' folder names are looked for); default: here. --says NAME (may
be repeated): a folder name the page may say, such as the game's folder for saves. Unlicense.
"""
import json, os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import audit, push


def problems(where, text, prof):
    return ['%s: %s' % (where, x) for x in audit.check('RELEASE.md', text.encode(), prof)[0]]


def gh(*a):
    r = subprocess.run(('gh',) + a, capture_output=True, text=True, env=dict(os.environ, GH_HOST='github.com'))
    if r.returncode:
        sys.exit('gh: %s' % r.stderr.strip()[-300:])
    return json.loads(r.stdout)


def published(repo, prof):
    """(number of pages, problems) of a repository's release pages"""
    bad, n, page = [], 0, 1
    while True:
        rs = gh('api', 'repos/%s/releases?per_page=100&page=%d' % (repo, page))
        for r in rs:
            n += 1
            for part, text in (('title', r.get('name')), ('notes', r.get('body')), ('tag', r.get('tag_name')),
                               ('files', '\n'.join('%s\n%s' % (a['name'], a.get('label') or '') for a in r['assets']))):
                bad += problems('%s %s, %s' % (repo, r['tag_name'], part), text or '', prof)
        if len(rs) < 100:
            return n, bad
        page += 1


def main(argv):
    o, rest, said, i = {}, [], [], 0
    while i < len(argv):
        if argv[i] in ('--profile', '--project', '--title', '--published') and i + 1 < len(argv):
            o[argv[i][2:]] = argv[i + 1]
            i += 1
        elif argv[i] == '--says' and i + 1 < len(argv):
            said.append(argv[i + 1])
            i += 1
        else:
            rest.append(argv[i])
        i += 1
    draft = 'title' in o and len(rest) == 1
    if 'profile' not in o or draft == ('published' in o) or (rest and not draft):
        sys.exit(__doc__)
    prof = push.load_profile(o['profile'], '.', o.get('project'), said)
    if draft:
        with open(rest[0], encoding='utf-8') as fh:
            text = fh.read()
        if not text.strip():
            sys.exit('%s is empty' % rest[0])
        n, bad = 1, problems('title', o['title'], prof) + problems('notes', text, prof)
    else:
        n, bad = published(o['published'], prof)
    for x in bad:
        print('NOT PUBLISHABLE  %s' % x)
    print('%d release pages, %d problems' % (n, len(bad)))
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main(sys.argv[1:])
