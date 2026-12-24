#!/usr/bin/env python3
"""Check a tree (a public export) for anything that must not be published.

    audit.py TREE --profile NAME [--history] [--projects DIR --public-repos FILE [--own NAME]]

The toolkits publish only hand-written code. This fails (exit 1) if TREE holds:
  game programs      by name (the profile's program extensions) or by contents (the profile's
                     magic: an MZ, ELF, NCCH... header, an ISO 9660 disc), whatever the name
  game assets        the profile's sound, movie, texture and archive extensions
  generated C        the translator's marker in a C file's first lines, or its shape (the profile
                     says which); generated C is the game's code in another form and is never shared.
                     A hand-written file shaped like generated C says "audit: not generated" in its
                     first 400 bytes, after a person has read it.
  key material       (profiles with keys) console-decryption words and key-shaped values: a braced
                     table of exactly 16 bytes or a 32-hex-digit string. Our ports take an
                     already-decrypted program from the player's own copy and never decrypt. A value
                     that is really something else passes with "audit: not a key" on its line.
  private files      the handoff notes, CLAUDE.md, farm files (.t7-needs, t7-*.sh), and what the
                     profile names
  private paths      home folders (a made-up one in a test passes with "audit: example" on its
                     line, as do /home/deck, /home/user and the like), the work folder, private repo names, session ids, the
                     maintainer's Gmail
  private setup      the names of the maintainer's own setup: its play sandbox, the Xbox base it
                     builds on, the launcher, and the games folder (the check MCLR added)
  private names      the maintainer's first name as a word (case-sensitive, so AntiStatic, AntAir267
                     and "ant" pass) and his machines by name or CPU/GPU model; text files only,
                     and not in third_party/ (other people's code)
  secrets            GitHub and Anthropic tokens, private keys, and personal (webmail) addresses
  big files          over the profile's big_fail size (AntBox: 8 MB)
and lists for a look (exit 0): images outside art/, and any file over 2 MB.
With --history it also checks every file in every commit of TREE's own git history, since a
public repository shows all of it (deleting a file later doesn't unpublish it).

Reviewed data files: a file AUDIT-ALLOW at TREE's top may name a path whose only finding is its
name (a program or asset extension: .bin, .dat, ...), one per line:
    path | what it is | who approved it, when
e.g.  game/citylight.bin | MC3/MC2 per-vertex colours, numbers only, zlib-packed | the maintainer, 2026-11-30
Such a file is printed "allowed:" instead of failing. Only the extension finding can be allowed:
contents that look like a program, generated C, keys, private paths or names always fail. A line
naming a path that isn't in the tree, or with an empty field, fails.

Merged 2026-11-30 from AntiStatic's and AntStation's tools/audit_public.py and AntBox's
tools/public/audit.sh (the idea, and the reminder about history, from pcrecomp's
tools/audit_repo.py, sp00nznet, MIT). AntTools' own (Unlicense). The patterns are written with
escapes so this file passes its own check.
"""
import hashlib, io, os, re, stat, subprocess, sys, tokenize

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import profiles

IMAGE_EXT = {'.png', '.jpg', '.jpeg', '.gif', '.webp'}
C_EXT = {'.c', '.h', '.cc', '.cpp', '.hpp', '.inc'}
LOOK_BIG = 2 << 20

# ("-internal" only in our own repositories' names: upstream text says "fully-internal", "-INTERNAL")
PRIVATE = re.compile(rb'D\x65vWork|local_[0-9a-f]{8}-|\x61ntair(?!267)|(?<![A-Za-z0-9-])A\x6etAir267(?:[/:]|\\{1,2}/?)[\w.-]+-int\x65rnal(?![A-Za-z0-9])|'
                     rb'(?<![A-Za-z0-9])(?:anttools|antbox|antbox360|antstation|antistatic(?:-recomp-toolkit)?|ant2ds|'
                     rb'[A-Za-z0-9]+(?:_[A-Za-z0-9]+)*-(?:native|recomp|recompiled))-int\x65rnal(?![A-Za-z0-9])', re.I)
# a personal email address (webmail), whoever's: a public repository names people by their
# no-reply or project addresses only. Other people's copyright and licence notices keep theirs
# (third_party/, NOTICE/LICENSE/AUTHORS files, Copyright and author lines). The maintainer's own
# address fails everywhere, those included: it is known here only by its SHA-256, so this public
# file doesn't hold it.
PERSONAL_MAIL = re.compile(rb'(?<![A-Za-z0-9._%+-])[A-Za-z0-9._%+-]{1,64}@(?:gmail|googlemail|outlook|hotmail|live|yahoo|icloud|me|proton|protonmail)\.(?:com|me)\b', re.I)
# home folders, except the usual example users (a Deck's, a test's made-up one); case-sensitive, so
# "PageUp/PageDown/Home/End" passes
EXAMPLE_USERS = rb'(?:deck|user|username|you|me|runner|ubuntu|janedoe|johndoe|ann|anna|otherperson|alice|bob|foo|example|name)\b'
HOME = re.compile(rb'/home/(?!' + EXAMPLE_USERS + rb')[a-z]')
# the private setup's own names: the play sandbox, the Xbox base it builds on, the launcher (any
# case), and the games folder (case-sensitive, so tests/games/ passes)
# (AntBox is built on the Xbox base and names it: its profile has setup_ok)
SETUP_NAMES = {'sandbox': rb'xr\x65vive', 'xbox base': rb'tak\x65dawn', 'launcher': rb'antr\x65comp'}
PRIVATE_GAMES = re.compile(rb'~/G\x61mes\b|(?<!/home/deck)(?<!GOG Galaxy)/G\x61mes/')
PRIVATE_NAME = re.compile(rb'\bA\x6et\b')    # the name alone, before 's or a colon too; case-sensitive
# the maintainer's machines, by name or by their CPU / GPU model (release notes say "an Intel CPU",
# "an RDNA 3.5 laptop GPU"). The farm drive only in phrases: T7 alone is a MIPS register.
PRIVATE_MACHINE = re.compile(
    rb"\bP\x65nguin(?:-360)?\b|\bthe T\x37\b|\bT\x37's\b|\bT\x37 (?:drive|farm|worker|SSD)\b|"
    rb"\bt\x37 (?:run|game|win|cross-check|encode|game-test)\b|Wi\x6e ?M\x61x|\bL\x61ppy\b|"
    rb"P\x48X-STUDIO|P\x68oenix-Reborn|M\x69xcraft|\bStub\x75ntu\b|"
    rb"i[3579]-1[0-9]{4}[A-Z]?\b|R\x79zen AI [0-9]|(?i:58\x300X3D)|HX 3\x370|\b8[89]0M\b")
# how the private work is organised: the sessions that do it, by
# phrase (one named by its game or toolkit, or this one; the word alone is ordinary), the coordinating one, the
# farm's helper, its run folders and variables, the shared rules file, and the machines' host names
# (lowercase; the capitalised ones are in PRIVATE_MACHINE)
_SP = rb"(?:[ \t]+\n?[ \t]*|\n[ \t]*)"          # spaces, or one line break (not a blank line)
_NOT_SESSION = (rb"(?!" + _SP + rb"(?:messages?|windows?|box(?:es)?|rooms?|channels?|features?|bubbles?|text|"
                rb"history|systems?|servers?|commands?|filters?|options?|settings|lines?|menus?|tabs?|buttons?)\b)")
_NAME = rb"[A-Z0-9](?:[\w&+'-]|[.:](?=\w))*:?"   # (a period or colon inside a name, not one ending a sentence)
PRIVATE_WORKFLOW = re.compile(
    rb"\b(?:this|other|another|owning|its" + _SP + rb"own|your" + _SP + rb"own|toolkit)" + _SP + rb"chats?\b" + _NOT_SESSION + rb"|"
    rb"(?-i:\b(?:[Tt]he|THE)" + _SP + _NAME + rb"(?:" + _SP + rb"(?:" + _NAME + rb"|&|and|of|for|the|to|in|a))" + rb"{0,8}"
    + _SP + rb"(?:[Cc]hats?|CHATS?)\b)" + _NOT_SESSION + rb"|"
    rb"\bR\x65comp" + _SP + rb"Advisor\b|\bt\x37" + _SP + rb"helper\b|\bwork/t\x37/|(?-i:\bT\x37_(?:[A-Za-z0-9_]+|\*))|"
    rb"\bCLAUDE-R\x55LES\b|"
    rb"(?-i:\bp\x65nguin-360\b|\bp\x68oenix\b|\bstub\x75ntu\b|\bl\x61ppy\b)", re.I)
SECRET = re.compile(rb'gh[pousr]_[A-Za-z0-9]{30,}|github_pat_[A-Za-z0-9_]{30,}|sk-\x61nt-[A-Za-z0-9-]{20,}|'
                    rb'-----BEGIN [A-Z ]*PRIVATE KEY-----')
PRIVATE_FILES = re.compile(r'(^|/)(CLAUDE\.md|\.t7-needs|t7-[^/]*\.sh)$')

KEY_WORDS = re.compile(rb'\bk\x69rk\w*|\bamctrl\b|\bnp\x64rm\b|\bkeys\.c\b|psp_\x6beys|'
                       rb'\bprx_?decrypt|\beboot_?decrypt|\bdecrypt_?(?:prx|eboot|module|ncch|cia)|'
                       rb'\bkey_?(?:table|vault|bank)\b|\baes_?key\b|\bb\x6fot9\b|\bseed\x64b\b|'
                       rb'\bslot0x[0-9a-f]{2}key|(?-i:\bKey[XY]\b)', re.I)
BYTE = rb'(?:0x[0-9a-fA-F]{1,2}|\d{1,3})'
KEY16 = re.compile(rb'\{\s*(?:' + BYTE + rb'\s*,\s*){15}' + BYTE + rb'\s*,?\s*\}')
HEX32 = re.compile(rb'["\'][0-9a-fA-F]{32}["\']')
NOT_KEY = b'audit: not a key'
NOT_GEN = b'audit: not generated'
OWN_MAIL_SHA256 = {'278e94a54da291d9e4516da995d8f08c92484b39e0c94349ffb4b13d7ca14438'}
NOTICE_FILES = re.compile(r'(^|/)(NOTICE|LICEN[CS]E|COPYING|AUTHORS|CONTRIBUTORS|CREDITS)[^/]*$', re.I)
NOTICE_LINE = re.compile(rb'copyright|\(c\)|\xc2\xa9|author|written by|maintainer|contributed by|licen[cs]e', re.I)
# an upstream credit line ("Created by Name <address>", " * Compression support by Name <address>"): only the
# credited address itself is passed, not another address on the same line
CREDIT = re.compile(rb'^[ \t]*(?:(?:[*#;/]+|--)[ \t]*)?(?:Created|(?:Compression |Original |Initial )?[Ss]upport) by '
                    rb"(?:[A-Z][a-z'-]+|[A-Z]\.)(?: (?:[A-Z][a-z'-]+|[A-Z]\.)){0,4} <\s*([^<>\s]+)\s*>")
EXAMPLE = b'audit: example'   # on a line whose home folder or email address is made up (a test's fake account)

# An audit's own source names what it looks for. In these files (by name: the toolkits' old
# tools/audit_public.py, still in their public histories, and AntTools' own), a name, path, setup or
# key-word finding is passed when it sits in a string literal (the module docstring included): the
# lines that define or describe the patterns. Anything else in them is checked as usual, and
# secrets and key-shaped values always are.
AUDIT_FILES = re.compile(r'(^|/)audit_public\.py$|(^|/)publish/(audit|profiles)\.py$')
PY_STRING = re.compile(rb'[rRbBuU]{0,2}("""|' + rb"'''" + rb'''|"|')(?:\\.|(?!\1).)*?\1''', re.S)

EXT_FINDING = 'a program or game-asset file type (by its name)'
ALLOW_FILE = 'AUDIT-ALLOW'


def line_of(data, pos):
    return data.count(b'\n', 0, pos) + 1


def line_text(data, pos):
    a = data.rfind(b'\n', 0, pos) + 1
    b = data.find(b'\n', pos)
    return data[a:b if b >= 0 else len(data)]


def pattern_spans(name, data):
    """byte ranges of an audit file's string literals and docstring (none for other files)"""
    if not AUDIT_FILES.search(name):
        return []
    # Python's own tokenizer (comments with an apostrophe would fool a regex); the regex only for
    # a file it can't read
    starts = [0]
    for line in data.splitlines(keepends=True):
        starts.append(starts[-1] + len(line))
    try:
        spans = []
        for t in tokenize.tokenize(io.BytesIO(data).readline):
            if t.type == tokenize.STRING or t.type in FSTRING_TOKENS:
                spans.append((_offset(data, starts, t.start), _offset(data, starts, t.end)))
        return spans
    except (tokenize.TokenError, SyntaxError, UnicodeDecodeError, IndentationError):
        return [m.span() for m in PY_STRING.finditer(data)]


FSTRING_TOKENS = {getattr(tokenize, n) for n in ('FSTRING_START', 'FSTRING_MIDDLE', 'FSTRING_END') if hasattr(tokenize, n)}


def _offset(data, starts, pos):
    """byte offset of a tokenize (row, column-in-characters) position"""
    row, col = pos
    a = starts[row - 1] if row - 1 < len(starts) else len(data)
    b = starts[row] if row < len(starts) else len(data)
    return a + len(data[a:b].decode('utf-8', 'replace')[:col].encode('utf-8'))


def first(rx, data, spans, skip=lambda m: False):
    """rx's first match outside the pattern spans (and not skipped), or None"""
    for m in rx.finditer(data):
        if not any(a <= m.start() < b for a, b in spans) and not skip(m):
            return m
    return None


# a note about a privacy problem of our own: what something published gave away, or where to look for it. No name
# need be spelled out for it to be private. It takes both halves (the published thing and what it carried), so
# a script or manual that says what it checks for passes (what happened is told in the past tense).
_IN = lambda n: rb'(?:[^.]|\.(?=\S)){0,%d}?' % n           # (within a sentence; version numbers have dots)
_OUT = (rb'(?:downloads?|releases?|assets?|appimages?|zips?|(?:public|published|source)\s+(?:source\s+)?'
        rb'(?:repo(?:sitory)?|tree|copy)|history|commits?|binar(?:y|ies))')
_NOT = lambda w: b''.join(rb'(?<!%s%s)' % (w, rb'\s' * n) for n in range(1, 6))      # (not after w, wrapped or not)
_WHOSE = (rb'(?:' + _NOT(b'your') + rb'home\s+(?:folder|directory|path)s?|project\'?s?\s+folders?|build\s+paths?|(?:personal|private)\s+paths?|folder\s+names?|'
          rb"(?:(?:first|last|real|account)\s+|user\s*)names?|(?:linux|windows)\s+(?:user|account)(?:'s)?(?!\s+(?:guide|manual|interface|settings|menu))|"
          rb"(?:the\s+)?(?:maintainer|builder)(?:'s)?|e-?mail|(?:computer|machine|PC)(?:'s)?\s+names?)")
PRIVATE_INCIDENT = re.compile(
    rb'\bpriv\x61cy-scan-20\d\d|\bpriv\x61cy\s*\(20\d\d-|\bpriv\x61cy[\s-]+(?:checked|fixed)\s+(?:download|release|build)|'
    rb'\b' + _OUT + rb'\b' + _IN(80) + rb'\b(?:(?:carried|gave\s+away|' + _NOT(b'memory') + rb'leaks|leaked|'
    rb'held|showed|contained|still\s+(?:names?|holds?|has|have|shows?))\b' + _IN(50) + rb'\b(?:' + _WHOSE +
    rb'|this\s+(?:computer|pc))|(?<!-)(?:named|names)\b' + _IN(50) + rb'\b' + _WHOSE + rb')\b|'
    rb'\b(?:gave\s+away|leaked)\b' + _IN(50) + rb'\b' + _WHOSE + rb'\b|'
    rb'\bleaks?\s+(?:of\s+)?(?:(?:the|our|a)\s+)?' + _WHOSE + rb'\b|'
    rb'\b' + _WHOSE + rb'\b[^.]{0,30}\b(?:which|that)\b' + _IN(50) + rb'\b(?:carried|leaked|gave\s+away)\b|'
    rb'\bcarried\b' + _IN(60) + rb'\b' + _WHOSE + rb'\b|'
    rb'\b(?:no\s+longer|not\s+any\s*more|now\s+without|free\s+of|stripped\s+of)\b' + _IN(60) + rb'\b(?:' + _WHOSE +
    rb'|paths?\s+(?:from|of|on)\s+(?:the|a|my|our|this)\s+(?:\w+\s+){0,2}(?:computer|pc|machine)s?)\b|'
    rb'\bpaths?\s+from\s+(?:the|my|our)\s+(?:\w+\s+){0,2}(?:computer|pc|machine)s?\b|'
    rb'\b(?:clean|cleaner|cleaned)\s+(?:downloads?|zips?|appimages?)\b|'
    rb'\b\d[\d,]*\s+strings\s+of\b[^.]{0,40}\b(?:folder|path|name)|'
    rb'\bearlier\b[^.]{0,25}\bcarried\b' + _IN(40) + rb'(?:/home\b|\b(?:paths?|names?)\b)|'
    rb'\bstrings?\s+of\s+the\s+(?:home\s+(?:folder|directory|path)|user\s+name)\b|'
    rb'\bscan(?:s|ned)?\b' + _IN(60) + rb'\b(?:no\s+(?:\w+\s+){0,2}' + _WHOSE + rb'|found\b(?!\s+no\b)' + _IN(40) + rb'\b' + _WHOSE + rb')\b|'
    rb'\bhistory\b[^.]{0,25}\brewrite\b[^.]{0,60}\b(?:names?|private|call|decides?)\b|'
    rb'\bnot\s+published\b[^.]{0,20}\bwaits\s+for\b', re.I)


def check(name, data, prof, history=False):
    """(problems, notes) for one file: name is its path in the tree, data its bytes. history: a blob of
    an already-public commit, where checks added after the first public releases (PRIVATE_WORKFLOW)
    are not applied: they can't be fixed there without rewriting a public history"""
    bad, look = [], []
    ext = os.path.splitext(name)[1].lower()
    base = os.path.basename(name)
    text = b'\0' not in data[:8192]
    exempt = name.startswith(prof['name_exempt'])

    magic = [what for off, sig, what in prof['magic'] if data[off:off + len(sig)] == sig]
    magic += [what for fn, what in prof['detect'] if fn(data)]
    if magic:
        bad.append(magic[0])
    elif ext in prof['program_ext'] or ext in prof['asset_ext']:
        bad.append(EXT_FINDING)

    if PRIVATE_FILES.search(name) or (prof['private_files'] and prof['private_files'].search(name)):
        bad.append('a private file (handoff notes or farm file)')

    if prof['gen_names'] and prof['gen_names'].search(name):
        bad.append('generated C or captured game data (by its name)')
    elif ext in C_EXT and text and NOT_GEN not in data[:400]:
        head = data[:400]
        if any(m in head for m in prof['gen_markers']) and (not prof['gen_needs'] or prof['gen_needs'].search(data)):
            bad.append('generated C (marker)')
        elif (prof['gen_fn'] and len(prof['gen_fn'][0].findall(data)) > prof['gen_fn'][1]) or \
                (prof['gen_table'] and prof['gen_table'].search(data)):
            bad.append('generated C (shape)')

    spans = pattern_spans(name, data)
    m = first(HOME, data, spans, lambda m: EXAMPLE in line_text(data, m.start()))
    if m:
        bad.append('a home folder (line %d)' % line_of(data, m.start()))
    for rx, what, sp in ((PRIVATE, 'a private path or name', spans),
                         (SECRET, 'a secret (token or private key)', []),
                         (PRIVATE_GAMES, 'the private games folder', spans)):
        m = first(rx, data, sp)
        if m:
            bad.append('%s (line %d)' % (what, line_of(data, m.start())))
    for m in PERSONAL_MAIL.finditer(data):
        if hashlib.sha256(m.group().lower()).hexdigest() in OWN_MAIL_SHA256:
            bad.append("the maintainer's own email address (line %d)" % line_of(data, m.start()))
            break
        line = line_text(data, m.start())
        c = CREDIT.match(line)          # (the credited address itself, at its own place in the line)
        credit = c and data.rfind(b'\n', 0, m.start()) + 1 + c.start(1) == m.start() and c.group(1) == m.group()
        if not (exempt or NOTICE_FILES.search(name) or NOTICE_LINE.search(line) or credit or EXAMPLE in line):
            bad.append('a personal email address (line %d)' % line_of(data, m.start()))
            break
    for what, rx in SETUP_NAMES.items():
        m = what not in prof['setup_ok'] and first(re.compile(rx, re.I), data, spans)
        if m:
            bad.append("the private setup's %s by name (line %d)" % (what, line_of(data, m.start())))

    if prof.get('project_names') and not history and not exempt:     # (every file: binaries name them too)
        m = first(prof['project_names'], data, spans)
        if m:
            bad.append('a private project by its folder name (%r, line %d)' % (m.group().decode(errors='replace'),
                                                                               line_of(data, m.start())))
    if text and not exempt:
        m = first(PRIVATE_NAME, data, spans)
        if m:
            bad.append("the maintainer's first name (line %d)" % line_of(data, m.start()))
        m = first(PRIVATE_MACHINE, data, spans)
        if m:
            bad.append("one of the maintainer's machines (%r, line %d)" % (m.group().decode(errors='replace'),
                                                                            line_of(data, m.start())))
        m = not history and first(PRIVATE_INCIDENT, data, spans)
        if m:
            bad.append("a note about a privacy problem of our own (%r, line %d)" % (
                b' '.join(m.group().split())[:60].decode(errors='replace'), line_of(data, m.start())))
        m = not history and first(PRIVATE_WORKFLOW, data, spans)
        if m:
            bad.append("the private workflow (%r, line %d)" % (m.group().decode(errors='replace'),
                                                               line_of(data, m.start())))
    if prof['keys'] and text and not exempt:
        for m in KEY_WORDS.finditer(data):
            if NOT_KEY not in line_text(data, m.start()) and not any(a <= m.start() < b for a, b in spans):
                bad.append('key material: %r (line %d)' % (m.group().decode(errors='replace'), line_of(data, m.start())))
        for rx in (KEY16, HEX32):
            for m in rx.finditer(data):
                if NOT_KEY not in line_text(data, m.start()):
                    bad.append('a key-shaped value, 16 bytes (line %d)' % line_of(data, m.start()))
    if prof['keys'] and (base == 'keys.c' or 'k\x69rk' in name.lower()):
        bad.append('a file named like decryption code')

    if prof['big_fail'] and len(data) > prof['big_fail']:
        bad.append('%.1f MB: game data?' % (len(data) / 1048576))
    elif len(data) > LOOK_BIG:
        look.append('%.1f MB' % (len(data) / 1048576))
    if ext in IMAGE_EXT and not name.startswith('art/'):
        look.append('an image outside art/: is it ours?')
    return bad, look


def read_allow(root):
    """{path: (what, approved)} from root/AUDIT-ALLOW, and the problems in the file itself"""
    allow, bad = {}, []
    p = os.path.join(root, ALLOW_FILE)
    if not os.path.exists(p):
        return allow, bad
    for n, line in enumerate(open(p, encoding='utf-8'), 1):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        f = [x.strip() for x in line.split('|')]
        if len(f) != 3 or not all(f):
            bad.append('%s line %d: needs "path | what it is | who approved it, when"' % (ALLOW_FILE, n)); continue
        if not os.path.isfile(os.path.join(root, f[0])):
            bad.append('%s line %d: %s is not in the tree' % (ALLOW_FILE, n, f[0])); continue
        allow[f[0]] = (f[1], f[2])
    return allow, bad


def apply_allow(rel, bad, allow):
    """(remaining problems, allowed note or None)"""
    if rel in allow and EXT_FINDING in bad:
        return [x for x in bad if x != EXT_FINDING], 'allowed: %s (%s; %s)' % (rel, allow[rel][0], allow[rel][1])
    return bad, None


def project_names(projects, own=(), public=(), owner=None):
    """the private project folders' names: the folders in `projects` (where this repository's own folder
    is) of 6+ characters with a dash, underscore or digit in them (so ordinary words don't match), less
    `own` and the names of public repositories (`public`)"""
    skip = {n.lower() for n in list(own) + list(public)}   # (names passed as written; folders checked below)
    mine = tuple(n.lower() + '-' for n in own if n)  # (this project's own folders: anttools-relkit-1 is AntTools')
    names = sorted(os.listdir(projects))           # (an error stops the export: never an empty list instead)
    pub, mine_l = {n.lower() for n in public}, {n.lower() for n in own if n}
    real = lambda n: not os.path.islink(os.path.join(projects, n)) and _is_dir(os.path.join(projects, n))
    # trusted folders: this repo's, and (by real folders only, never a public-named link) public ones
    homes = {os.path.realpath(os.path.join(projects, n)) for n in names
             if real(n) and (n.lower() in mine_l or n.lower() in pub or
                             (pub and owner and _publishes_as(os.path.join(projects, n), pub, owner)))}
    return [n for n in names if len(n) >= 6 and re.search(r'[-_0-9]', n) and n.lower() not in skip
            and not n.lower().startswith(mine) and _is_dir(os.path.join(projects, n))
            and os.path.realpath(os.path.join(projects, n)) not in homes]   # (a link to this repo or a public one:
                                                                            #  a former name, e.g. ps2box)


def gh_remote(url):
    """(owner, name) of a GitHub remote URL, both lowercase, or None (not GitHub, or not understood)"""
    m = (re.match(r'[A-Za-z][A-Za-z0-9+.-]*://(?:[^@/]+@)?([^/:]+)(?::\d+)?/+([^/]+)/+([^/\s]+?)(?:\.git)?/*$', url) or
         re.match(r'(?:[^@/:]+@)?([^/:]+):/*([^/]+)/+([^/\s]+?)(?:\.git)?/*$', url))
    if m and m.group(1).lower() in ('github.com', 'ssh.github.com', 'www.github.com'):
        return m.group(2).lower(), m.group(3).lower()
    return None


_GIT_ENV = {k: v for k, v in os.environ.items() if not k.startswith('GIT_')}   # (no GIT_DIR from outside)


def _origin(d):
    r = subprocess.run(['git', '-C', d, 'remote', 'get-url', 'origin'], capture_output=True, text=True, env=_GIT_ENV)
    return gh_remote(r.stdout.strip()) if r.returncode == 0 else None


def _gh_host(url):
    """the URL's host is GitHub's (whether or not the rest parses)"""
    m = re.match(r'[A-Za-z][A-Za-z0-9+.-]*://(?:[^@/]+@)?([^/:]+)', url) or re.match(r'(?:[^@/:]+@)?([^/:]+):', url)
    return bool(m) and m.group(1).lower() in ('github.com', 'ssh.github.com', 'www.github.com')


def _publishes_as(d, pub, owner):
    """d (a real project folder) has a public twin by `owner`: its own origin (less the private twin's
    -internal suffix) is public, or a clone in its work/public/ has a public origin, exactly"""
    o = _origin(d) if os.path.exists(os.path.join(d, '.git')) else None
    if o and o[0] == owner and (o[1] in pub or re.sub(r'-int\x65rnal$', '', o[1]) in pub):
        return True
    w = os.path.join(d, 'work', 'public')
    if not os.path.isdir(w) or any(os.path.islink(x) for x in (os.path.join(d, 'work'), w)):
        return False                                # (real folders only: a link could borrow others' clones)
    for c in sorted(os.listdir(w)):
        if not os.path.islink(os.path.join(w, c)) and os.path.exists(os.path.join(w, c, '.git')):
            o = _origin(os.path.join(w, c))
            if o and o[0] == owner and o[1] in pub:
                return True
    return False


def _is_dir(p):
    try:
        return stat.S_ISDIR(os.stat(p).st_mode)
    except FileNotFoundError:
        if os.path.islink(p):                      # (a dangling link is no project; other errors stop)
            return False
        raise


def main_checkout(root):
    """the project's own folder: root, or for a git worktree the checkout it belongs to (a worktree can sit
    anywhere, and the folders beside it are not the projects)"""
    r = subprocess.run(['git', '-C', root, 'rev-parse', '--path-format=absolute', '--git-common-dir'],
                       capture_output=True, text=True, env=_GIT_ENV)
    d = r.stdout.strip()
    if r.returncode or os.path.basename(d) != '.git':
        return os.path.realpath(root)                 # (a submodule or a bare repository: where it is)
    return os.path.realpath(os.path.dirname(d))


def github_owner(root):
    """the owner of root's GitHub origin (lowercase), or None"""
    return (_origin(root) or (None,))[0]


def public_repos(root):
    """the owner's public repositories' names (GitHub, through gh), for project_names; None if gh can't say.
    ANT_PUBLIC_REPOS=FILE (names, one a line) instead. No GitHub remote at all: no public repositories."""
    if os.environ.get('ANT_PUBLIC_REPOS'):
        return [l.strip() for l in open(os.environ['ANT_PUBLIC_REPOS']) if l.strip()]
    r = subprocess.run(['git', '-C', root, 'remote', '-v'], capture_output=True, text=True, env=_GIT_ENV)
    if r.returncode != 0:
        return None
    owners, origin = set(), None
    for line in r.stdout.splitlines():             # (every remote, fetch and push)
        f = line.split()
        if len(f) < 2:
            continue
        g = gh_remote(f[1])
        if not g and _gh_host(f[1]):
            return None                             # (a GitHub URL this can't read: stop)
        if g:
            owners.add(g[0])
            if f[0] == 'origin':
                if origin not in (None, g[0]):
                    return None                     # (origin's fetch and push owners differ: stop)
                origin = g[0]
    if len(owners) > 1:                             # (a fork's upstream: origin's owner is ours; else stop)
        if origin is None:
            return None
        owners = {origin}
    names = []
    for o in sorted(owners):
        r = subprocess.run(['gh', 'repo', 'list', o, '--visibility', 'public', '--limit', '100000', '--json',
                            'name', '--jq', '.[].name'], capture_output=True, text=True,
                           env=dict(os.environ, GH_HOST='github.com'))
        if r.returncode != 0:
            return None
        names += r.stdout.split()
    return names


def with_projects(prof, names):
    """prof, with a check for the names of the private projects beside this one (trees only)"""
    d = dict(prof)
    alts = []
    for n in names:
        alts.append(rb'(?<![A-Za-z0-9-])' + re.escape(n.encode()) + rb'(?![A-Za-z0-9-])')   # (_name_ too)
        alts.append(re.escape(n.encode('utf-16-le')) + rb'(?![A-Za-z0-9-]\x00)')   # (Windows strings: a length
                                                                                  #  word may come before)
    d['project_names'] = re.compile(b'|'.join(alts), re.I) if names else None
    return d


def audit_tree(root, prof, allow, out=print):
    bad = look = 0
    for dirpath, dirs, files in os.walk(root):
        dirs[:] = sorted(d for d in dirs if d != '.git')
        for f in sorted(files):
            p = os.path.join(dirpath, f)
            if os.path.islink(p):
                continue
            rel = os.path.relpath(p, root)
            with open(p, 'rb') as fh:
                b, l = check(rel, fh.read(), prof)
            b, note = apply_allow(rel, b, allow)
            if note:
                out(note)
            for x in b:
                out('NOT PUBLISHABLE  %s: %s' % (rel, x)); bad += 1
            for x in l:
                out('look             %s: %s' % (rel, x)); look += 1
    return bad, look


def audit_history(root, prof, allow, out=print):
    """every blob in every commit of root's own history (each blob checked once)"""
    if not os.path.isdir(os.path.join(root, '.git')):
        return 0
    try:
        revs = subprocess.run(['git', '-C', root, 'rev-list', '--all'], capture_output=True, text=True,
                              check=True).stdout.split()
    except (subprocess.CalledProcessError, FileNotFoundError):
        return 0
    bad, seen = 0, set()
    for rev in revs:
        ls = subprocess.run(['git', '-C', root, 'ls-tree', '-r', rev], capture_output=True, text=True).stdout
        for line in ls.splitlines():
            meta, path = line.split('\t', 1)
            kind, blob = meta.split()[1:3]
            if kind != 'blob' or (blob, path) in seen:
                continue
            seen.add((blob, path))
            data = subprocess.run(['git', '-C', root, 'cat-file', 'blob', blob], capture_output=True).stdout
            for x in apply_allow(path, check(path, data, prof, history=True)[0], allow)[0]:
                out('NOT PUBLISHABLE  %s (in commit %s): %s' % (path, rev[:10], x)); bad += 1
    return bad


def audit(root, profile, history=False, out=print):
    """number of problems in root (0: publishable)"""
    prof = profiles.get(profile) if isinstance(profile, str) else profile
    allow, abad = read_allow(root)
    for x in abad:
        out('NOT PUBLISHABLE  %s' % x)
    bad, look = audit_tree(root, prof, allow, out)
    bad += len(abad)
    if history:
        bad += audit_history(root, prof, allow, out)
    out('%d problems, %d to look at' % (bad, look))
    return bad


def main(argv):
    args = [a for a in argv if not a.startswith('--')]
    prof = None
    for i, a in enumerate(argv):
        if a == '--profile' and i + 1 < len(argv):
            prof = argv[i + 1]
            args.remove(prof)
        elif a.startswith('--profile='):
            prof = a.split('=', 1)[1]
        elif a in ('--projects', '--public-repos', '--own') and i + 1 < len(argv):
            args.remove(argv[i + 1])
    if len(args) != 1 or not prof:
        sys.exit(__doc__)
    p = profiles.get(prof)
    opt = {a: argv[i + 1] for i, a in enumerate(argv) if a in ('--projects', '--public-repos', '--own') and i + 1 < len(argv)}
    if '--projects' in opt:
        public = [l.strip() for l in open(opt['--public-repos'])] if '--public-repos' in opt else None
        if public is None:
            sys.exit('--projects needs --public-repos FILE (the public repositories\' names, one a line)')
        own = opt.get('--own', '')
        p = with_projects(p, project_names(opt['--projects'], [own], public,
                                           github_owner(os.path.join(opt['--projects'], own)) if own else None))
    sys.exit(1 if audit(args[0], p, '--history' in argv) else 0)


if __name__ == '__main__':
    main(sys.argv[1:])
