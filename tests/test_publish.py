"""Tests for publish/: python3 -m unittest discover tests  (or python3 tests/test_publish.py)

Private words are built with escapes so this file passes the audit itself.
"""
import os, re, shutil, subprocess, sys, tempfile, unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'publish'))
import audit, profiles, push

NAME = 'A\x6et'
HOME = '/home/someone'           # made up (audit: example)
GMAIL = 'some.one@gmail.com'     # made up: any personal webmail address fails (audit: example)


def probs(name, data, profile='plain'):
    return audit.check(name, data if isinstance(data, bytes) else data.encode(), profiles.get(profile))[0]


class Check(unittest.TestCase):
    def test_clean(self):
        self.assertEqual(probs('src/a.c', 'int main(void) { return 0; } /* AntiStatic, AntAir267, ant */'), [])

    def test_private_names(self):
        for text in ('see %s/x' % HOME, 'ask %s' % NAME, "%s's rule" % NAME, 'mail ' + GMAIL,
                     '~/Dev' + 'Work/x', 'repo foo-native-' + 'internal', 'built on the T' + '7',
                     'tested on the Win' + ' Max', 'HX 3' + '70 here', 'xr' + 'evive sandbox',
                     'Antr' + 'ecomp launcher', '~/G' + 'ames/x', 'ghp_' + 'a' * 36):
            self.assertTrue(probs('doc.md', text), text)

    def test_private_workflow(self):
        # the chats, the farm's helper and files, the rules file (made-up examples)
        for text in ('asked the OLDR2 c' + 'hat', 'from the AntStation c' + 'hat', 'the Second Lap 3 c' + 'hat',
                     'this c' + 'hat decided', 'other c' + 'hats', 'its own c' + 'hat', 'R' + 'ecomp Advisor said',
                     'the t' + '7 helper', 'logs in work/t' + '7/20261203', 'make -j$T' + '7_JOBS', 'T' + '7_MAX_JOBS=2',
                     'see CLAUDE-R' + 'ULES', 'on p' + 'enguin-360', 'ssh p' + 'hoenix', 'built on s' + 'tubuntu', 'The OLDR2 c' + 'hat', 'the Fast & Loud c' + 'hat',
                     'the Need for Speed c' + 'hat', 'the AntStation\nc' + 'hat', 'its own\nc' + 'hat', 'T' + '7_jobs', 'T' + '7_*',
                     'the Old Racer: Second Lap c' + 'hat', 'The OLDR2 c' + 'hat logs its decisions'):
            self.assertTrue(probs('DESIGN.md', text), text)

    def test_workflow_not_in_history(self):
        # added after the first public releases: an old public commit isn't failed for it
        prof = profiles.get('plain')
        self.assertEqual(audit.check('DESIGN.md', b'the OLDR2 c' b'hat', prof, history=True)[0], [])
        self.assertTrue(audit.check('DESIGN.md', b'the OLDR2 c' b'hat', prof)[0])
        self.assertEqual(audit.check('a.sh', b'ssh s' b'tubuntu', prof, history=True)[0], [])

    def test_workflow_lookalikes(self):
        for text in ('a chat window', 'voice chat in the lobby', 'in-game chat', 'every chat message', 'other chat messages',
                     'another chat window', 'the Lobby chat window',
                     'See the README. Chat is off.', 'Select the Voice Chat menu', 'Click the Lobby chat tab',
                     'R' + 'ecomp Advisory Board', 'CLAUDE-R' + 'ULESET', 'its own\n\nchat', 'the chat log', 'Phoenix Wright', 'chatter',
                     'MIPS $t' + '7', 'u32 t' + '7_save;', 'PENGUIN_SPEED'):
            self.assertEqual(probs('a.c', text, 'antstation'), [], text)

    def test_upstream_wording(self):
        # vendored upstream text keeps its words (pack/'s zstd and erofs, Zig's headers)
        for text in ('a normal (fully-int' + 'ernal) compression', 'UCS-4-INT' + 'ERNAL', 'on a Ryzen 3600 at 3.6 GHz'):
            self.assertEqual(probs('src/z.c', text), [], text)
        self.assertEqual(probs('src/read.c', ' * Created by Someone <%s>' % GMAIL), [])
        self.assertEqual(probs('doc.md', 'AnotherAntAir267/other-int' + 'ernal'), [])
        self.assertEqual(probs('src/read.c', ' * Compression support by Some One <%s>' % GMAIL), [])
        for text in ('git@github.com:AntAir267/AntTools-int' + 'ernal.git', 'clone wreckless-recomp-int' + 'ernal',
                     'antbox-int' + 'ernal', 'the R' + 'yzen AI 9 here', 'game_demo-recomp-int' + 'ernal',
                     'a 5800x' + '3d desktop', 'mail Contact support by email at ' + GMAIL,
                     'mail recreated by ' + GMAIL, ' * Created by a script. Send logs to ' + GMAIL,
                     'C:\\src\\AntAir267\\other-int' + 'ernal', '"C:\\\\src\\\\AntAir267\\\\other-int' + 'ernal"',
                     'Contact support by email at <%s>' % GMAIL, 'Created by a script. Send logs to <%s>' % GMAIL,
                     ' * Created by Alex <someone@example.org>. Send logs to ' + GMAIL, ' * Ported by Some One <%s>' % GMAIL,
                     'https:\\/\\/github.com\\/AntAir267\\/other-int' + 'ernal.git', '_AntTools-int' + 'ernal.git_',
                     '_AntAir267/other-int' + 'ernal.git_', 'Contact support by Email <%s>' % GMAIL,
                     'Created by CI. Contact Bob <%s>' % GMAIL):
            self.assertTrue(probs('doc.md', text), text)

    def test_allowed_lookalikes(self):
        for text in ('example: /home/deck/G' + 'ames/x.AppImage', '/home/user/file', 'PageUp/PageDown/Home/End',
                     'MIPS register T' + '7 = 15', 'static int key_x, key_y;'):
            self.assertEqual(probs('a.c', text, 'ant2ds'), [], text)

    def test_example_marker(self):
        self.assertTrue(probs('t.c', '"/ho' + 'me/untouched"'))
        self.assertEqual(probs('t.c', '"/ho' + 'me/untouched" /* audit: example */'), [])
        self.assertEqual(probs('t.c', '"%s" /* audit: example */' % GMAIL), [])   # someone else's: passes

    def test_audit_pattern_lines(self):
        kw = 'k' + 'irk'
        src = ('"""Checks for:\n  key words   %s, amctrl\n"""\n'
               'KEY_WORDS = re.compile(rb"\\b%s|D' 'evWork|A' 'nt")\n'
               'if "%s" in name.lower(): pass\n' % (kw, kw, kw))
        self.assertEqual(probs('tools/audit_public.py', src, 'antstation'), [])
        # the same outside a string, or in another file: caught
        self.assertTrue(probs('tools/audit_public.py', src + '%s_decrypt(x)\n' % kw, 'antstation'))
        self.assertTrue(probs('tools/audit_public.py', src + '# by A' + 'nt\n', 'antstation'))
        self.assertTrue(probs('tools/other.py', src, 'antstation'))
        # secrets and key-shaped values: caught even inside strings
        key = '{' + ','.join(['0x11'] * 16) + '}'
        self.assertTrue(probs('tools/audit_public.py', src + 'K = "%s"\n' % key, 'antstation'))
        self.assertTrue(probs('tools/audit_public.py', src + 'T = "gh' 'p_%s"\n' % ('a' * 36), 'antstation'))

    def test_mail(self):
        other = 'jane.doe@gmail.com'    # audit: example
        self.assertTrue(probs('src/a.c', '/* ask %s */' % other))
        self.assertEqual(probs('src/a.c', '/* Copyright 2019 Jane Doe <%s> */' % other), [])
        self.assertEqual(probs('third_party/x/a.h', '/* %s */' % other), [])
        self.assertEqual(probs('NOTICE', 'Jane Doe %s' % other), [])
        # the maintainer's own address fails even in a notice (known by its hash; a made-up one here)
        import hashlib
        own = 'maint.ainer@gmail.com'   # audit: example
        audit.OWN_MAIL_SHA256.add(hashlib.sha256(own.encode()).hexdigest())
        try:
            self.assertTrue(probs('src/a.c', '/* Copyright 2026 <%s> */' % own))
            self.assertTrue(probs('third_party/x/a.h', '/* %s */' % own.upper()))
            self.assertTrue(probs('t.c', '"%s" /* audit: example */' % own))   # never passed
        finally:
            audit.OWN_MAIL_SHA256.discard(hashlib.sha256(own.encode()).hexdigest())

    def test_third_party_exempt_from_names(self):
        self.assertEqual(probs('third_party/x/a.c', 'by the T' + '7 team'), [])
        self.assertTrue(probs('src/a.c', 'by the T' + '7 team'))

    def test_setup_ok(self):
        text = 'built on Tak' + 'edawn'
        self.assertTrue(probs('README.md', text, 'antstation'))
        self.assertEqual(probs('README.md', text, 'antbox'), [])

    def test_programs(self):
        self.assertTrue(probs('x.txt', b'MZ\x90\0' + b'\0' * 64, 'antistatic'))
        self.assertTrue(probs('x.txt', b'\x7fELF' + b'\0' * 64, 'antstation'))
        self.assertTrue(probs('x.dat', b'hello', 'antstation'))
        iso = b'\0' * 0x8001 + b'CD001'
        for p in profiles.PROFILES:
            self.assertTrue(probs('disc.raw', iso, p), p)

    def test_generated(self):
        self.assertTrue(probs('gen/a.c', b"/* Generated from the user's game files */\n", 'antistatic'))
        self.assertTrue(probs('gen/a.c', b'/* generated by tools/recomp.py */\n', 'ant2ds'))
        many = b''.join(b'void f_%08x(void) {}\n' % i for i in range(201))
        self.assertTrue(probs('a.c', many, 'antstation'))
        self.assertEqual(probs('a.c', b'/* audit: not generated */\n' + many, 'antstation'), [])
        self.assertTrue(probs('src/recomp_0001.c', b'', 'antbox'))
        banner = b'/* Auto-generated by tools/recomp */\n'
        self.assertEqual(probs('a.c', banner, 'antbox'), [])
        self.assertTrue(probs('a.c', banner + b'MEM32(0)', 'antbox'))
        # the generator's own source names its marker: only C files are checked
        self.assertEqual(probs('tools/recomp.py', b"w('/* Generated from the user's game files */')", 'antistatic'), [])

    def test_keys(self):
        key = '{' + ','.join(['0x11'] * 16) + '}'
        self.assertTrue(probs('a.c', 'u8 k[] = %s;' % key, 'antstation'))
        self.assertEqual(probs('a.c', 'u8 k[] = %s; /* audit: not a key */' % key, 'antstation'), [])
        self.assertTrue(probs('a.c', 'load b' + 'oot9.bin', 'ant2ds'))
        self.assertEqual(probs('a.c', 'u8 k[] = %s;' % key, 'antistatic'), [])

    def test_private_files(self):
        for p, prof in (('CLAUDE.md', 'plain'), ('.t7-needs', 'plain'), ('tools/t7-build.sh', 'plain'),
                        ('ANTBOX.md', 'antbox'), ('tests/games/x/a.c', 'antstation')):
            self.assertTrue(probs(p, b'', prof), p)

    def test_big(self):
        self.assertTrue(probs('a.txt', b'x' * (9 << 20), 'antbox'))
        self.assertEqual(probs('a.txt', b'x' * (9 << 20), 'antistatic'), [])


def sh(*a, cwd):
    return subprocess.run(a, cwd=cwd, capture_output=True, text=True)


def fake_pe(clr):
    """a minimal PE32 header; clr: set data directory 14 (the CLR header)"""
    import struct
    d = bytearray(0x400)
    d[:2] = b'MZ'
    struct.pack_into('<I', d, 0x3c, 0x80)
    d[0x80:0x84] = b'PE\0\0'
    opt = 0x80 + 24
    struct.pack_into('<H', d, 0x80 + 20, 224)           # SizeOfOptionalHeader (PE32)
    struct.pack_into('<H', d, opt, 0x10b)
    struct.pack_into('<I', d, opt + 92, 16)              # NumberOfRvaAndSizes
    if clr:
        struct.pack_into('<II', d, opt + 96 + 14 * 8, 0x2008, 0x48)
    return bytes(d)


TD6 = 'zz-made-up-42'       # (a made-up private folder)


class GamesFolder(unittest.TestCase):
    """the maintainer's games folder, and not the stores' own default folders"""
    def test_folder(self):
        g = 'G\x61mes'
        for t in ('/mnt/x/%s/play' % g, '~/%s' % g, 'D:/GOG/%s/x' % g):
            self.assertTrue(any('games folder' in x for x in probs('src/a.c', t)), t)
        for t in ('"C:/Program Files (x86)/GOG Galaxy/%s/Some Game"' % g, 'C:/GOG %s/Some Game' % g, '/home/deck/%s/x' % g):
            self.assertEqual(probs('src/a.c', t), [], t)


class Incident(unittest.TestCase):
    """notes on a privacy problem of our own, with no name in them (made-up ones)"""
    P = 'priv' + 'acy'

    def bad(self, t, path='DESIGN.md', **k):
        return [x for x in audit.check(path, t.encode(), profiles.get('plain'), **k)[0] if 'problem of our own' in x]

    def test_caught(self):
        for t in ('- %s (2031-01-02): looked at everything' % self.P, 'see work/%s-scan-2031-01-02.md' % self.P,
                  'every download v0.1.0-v0.9.1 c\x61rried paths naming the\n  home folder of the builder',
                  'The public source repo n\x61mes the\nmaintainer by nickname', 'the old zips le\x61ked an e-mail',
                  'future exports need it, the hist\x6fry a rewr' 'ite (their call)',
                  'the zip on the site le\x61ks build paths and the Windows user',
                  'a %s-checked download' % self.P, '912 str\x69ngs of the h\x6fme folder',
                  'a third sc\x61n by hand: no home paths', 'The sc\x61n found build paths.',
                  "The sc\x61n found the builder's home directory.", 'a le\x61k of our build paths', 'the home folder, which the old zips c\x61rried',
                  'The old zips le\x61ked your email address.', 'The sc\x61n found no private paths.',
                  'The download c\x61rried my username', 'The sc\x61n found usernames in the binaries.',
                  'The sc\x61n found no remaining build paths.',
                  'The files no l\x6fnger hold p\x61ths from the build computer.', 'a cle\x61ner download',
                  'The zip is now with\x6fut the user name in it', 'It c\x61rried build-folder names', '1,204 str\x69ngs of the old folder', 'every earlier one c\x61rried /home/<user>/x', 'built today, NOT publi' 'shed (waits for a yes)', 'the rele\x61se still has the user name in it'):
            self.assertTrue(self.bad(t), t)

    def test_passes(self):
        for t in ('refuses a download that names this computer', 'echo "release: the AppImage names this PC"',
                  'echo "== the %s audit (every file)"' % self.P, 'put it anywhere in your home folder',
                  'The save is read from the home folder that you chose.', 'It scans the folder and finds no saves.',
                  'The release fixes memory leaks when editing the user name',
                  'The sc\x61n found 3 saves in your\n  home folder', 'The release fixes memory\nleaks when editing the user name',
                  'The release/x.py --names FILE option lists project folders.', 'The zip contained a Windows user guide', 'fixed a memory leak in the name list', 'Fix a memory leak when setting the user name',
                  'Scan found no files in your home folder', 'The scan found 3 saves in your home folder.', "the driver's full name", 'credits show each full name', 'a leaked buffer, its name in the log',
                  'The audit looks for the home folder and e-mail address in every release.',
                  'Run a %s scan before each release.' % self.P, 'Refuse releases that carry build paths.',
                  'Each commit carries an e-mail address.', 'Rewriting history is never done.', 'this release carries SDL3 and its licence',
                  'Your saves stay in your home folder. The download is 60 MB.'):
            self.assertEqual(self.bad(t), [], t)

    def test_where(self):
        t = 'the old zips le\x61ked an e-mail'
        self.assertEqual(self.bad(t, history=True), [])            # (published already: trees only)
        self.assertEqual(self.bad(t, path='third_party/x/a.md'), [])


class Push(unittest.TestCase):
    """publish/push.py: what a push makes public, on a repository and a remote of its own"""
    NOTE = 'the old zips le\x61ked an e-mail\n'

    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.repo, self.remote, self.list = (os.path.join(self.d, n) for n in ('proj', 'remote.git', 'public'))
        sh('git', 'init', '-q', '--bare', self.remote, cwd=self.d)
        sh('git', 'init', '-q', '-b', 'main', self.repo, cwd=self.d)
        self.git('remote', 'add', 'origin', self.remote)
        with open(self.list, 'w') as fh:
            fh.write('open-1\n')
        self.env = dict(os.environ, ANT_PUBLIC_REPOS=self.list)
        self.env.pop('ANT_PUSH_READ', None)
        self.commit('a.txt', 'one\n', 'first')
        self.assertTrue(push.install(self.repo, 'plain'))

    def tearDown(self):
        shutil.rmtree(self.d)

    def git(self, *a, mail='1+x@users.noreply.github.com', **env):
        return subprocess.run(['git', '-C', self.repo, '-c', 'user.name=t', '-c', 'user.email=' + mail, *a],
                              capture_output=True, text=True, env=dict(getattr(self, 'env', os.environ), **env))

    def commit(self, f, text, msg, **k):
        with open(os.path.join(self.repo, f), 'w') as fh:
            fh.write(text)
        self.git('add', '-A')
        r = self.git('commit', '-qm', msg, **k)
        self.assertEqual(r.returncode, 0, r.stderr)

    def push(self, *a, **env):
        r = self.git('push', 'origin', *(a or ('main',)), **env)
        return r.returncode, r.stdout + r.stderr

    def has(self):
        return sh('git', 'for-each-ref', '--format=%(refname)', cwd=self.remote).stdout.split()

    def test_read_then_pushed(self):
        rc, out = self.push()
        self.assertNotEqual(rc, 0)
        self.assertIn('+one', out)                          # (the diff is shown)
        self.assertEqual(self.has(), [])
        code = re.search(r'ANT_PUSH_READ=(\w+)', out).group(1)
        self.assertEqual(self.push(ANT_PUSH_READ='0' * 10)[0] != 0, True)
        self.assertEqual(self.push(ANT_PUSH_READ=code)[0], 0)
        self.commit('b.txt', 'two\n', 'second')
        rc, out = self.push(ANT_PUSH_READ=code)             # (the code was for the other commits)
        self.assertNotEqual(rc, 0)
        self.assertIn('+two', out)
        self.assertNotIn('+one', out)                       # (only what the remote lacks)

    def refused(self, *a):
        rc, out = self.push(*a)
        self.assertNotEqual(rc, 0)
        self.assertIn('NOT PUBLISHABLE', out)
        self.assertNotIn('ANT_PUSH_READ', out)
        self.assertEqual(self.has(), [])
        return out

    def test_file(self):
        self.commit('NOTES.md', self.NOTE, 'notes')
        self.refused()

    def test_added_then_removed(self):
        self.commit('NOTES.md', self.NOTE, 'notes')
        self.commit('NOTES.md', 'nothing\n', 'tidy')
        self.assertIn('NOTES.md (commit', self.refused())

    def test_messages(self):
        self.commit('b.txt', 'two\n', 'Remove a note: ' + self.NOTE)
        self.assertIn("'s text", self.refused())
        self.git('reset', '-q', '--hard', 'HEAD~1')
        self.git('tag', '-a', 'v1', '-m', self.NOTE)
        self.assertIn('tag ', self.refused('main', 'v1'))

    def test_address(self):
        self.commit('b.txt', 'two\n', 'second', mail='some' '.one@gm' 'ail.com')
        self.assertIn('personal address', self.refused())

    def test_neighbour(self):
        os.mkdir(os.path.join(self.d, 'secret-42'))
        os.mkdir(os.path.join(self.d, 'open-1'))
        self.commit('b.txt', 'as in open-1\n', 'second')
        self.assertNotIn('NOT PUBLISHABLE', self.push()[1])
        self.commit('c.txt', 'x\n', 'as in secret-42')
        self.refused()

    def test_worktree(self):
        os.mkdir(os.path.join(self.d, 'secret-42'))
        w = os.path.join(self.repo, 'work', 'rel')
        self.git('worktree', 'add', '-q', w)
        self.assertEqual(audit.main_checkout(w), os.path.realpath(self.repo))
        self.assertEqual(audit.main_checkout(self.repo), os.path.realpath(self.repo))
        with open(os.path.join(w, 'c.txt'), 'w') as fh:
            fh.write('as in secret-42\n')
        for a in (('add', '-A'), ('commit', '-qm', 'c')):
            self.git('-C', w, *a)
        r = self.git('-C', w, 'push', 'origin', 'HEAD:refs/heads/main')
        self.assertIn('NOT PUBLISHABLE', r.stdout)
        os.rename(self.remote, os.path.join(self.d, 'moved.git'))        # (an address relative to the worktree)
        r = self.git('-C', w, 'push', '../../../moved.git', 'HEAD:refs/heads/main')
        self.assertIn('NOT PUBLISHABLE', r.stdout)
        os.rename(os.path.join(self.d, 'moved.git'), self.remote)
        self.assertEqual(self.has(), [])

    def test_other_hook_kept(self):
        p = push.hook_path(self.repo)
        with open(p, 'w') as fh:
            fh.write('#!/bin/sh\nexit 0\n')
        self.assertFalse(push.install(self.repo, 'plain'))
        with open(p) as fh:
            self.assertNotIn('push.py', fh.read())

    def test_other_remote_is_not_published(self):
        """a commit another (private) remote has is new to this one, whatever refs/remotes says"""
        self.commit('NOTES.md', self.NOTE, 'notes')
        head = self.git('rev-parse', 'HEAD').stdout.strip()
        for r in ('private/main', 'origin/main'):                 # (the second: a stale one)
            self.git('update-ref', 'refs/remotes/' + r, head)
        self.refused()

    def test_ref_with_spaces(self):
        self.commit('NOTES.md', self.NOTE, 'notes')
        self.refused('HEAD@{0 seconds ago}:refs/heads/main')

    def test_tags_of_tags_and_files(self):
        self.git('tag', '-a', 'in', '-m', self.NOTE)
        self.git('tag', '-a', 'out', '-m', 'fine', 'in')
        self.assertIn('tag ', self.refused('main', 'out'))
        self.git('tag', 'file', 'HEAD:a.txt')
        rc, out = self.push('file')
        self.assertNotEqual(rc, 0)
        self.assertIn('not a commit', out)
        self.assertEqual(self.has(), [])

    def test_replaced_commit(self):
        """what is sent is the original, so that is what is checked"""
        clean = self.git('rev-parse', 'HEAD').stdout.strip()
        self.commit('NOTES.md', self.NOTE, 'notes')
        self.git('replace', 'HEAD', clean)
        self.refused()

    def test_merged_tag_and_attributes(self):
        """a signed tag's message lives on in the commit that merges it; a "-diff" file is shown all the same"""
        head = self.git('rev-parse', 'HEAD').stdout.strip()
        raw = self.git('cat-file', 'commit', head).stdout
        tag = 'object %s\n type commit\n tag x\n tagger t <t@t> 0 +0000\n \n %s' % (head, self.NOTE)
        raw = raw.replace('author ', 'parent %s\nauthor ' % head, 1).replace('\n\n', '\nmergetag ' + tag + '\n', 1)
        c = subprocess.run(['git', '-C', self.repo, 'hash-object', '-t', 'commit', '-w', '--literally', '--stdin'],
                           input=raw, capture_output=True, text=True).stdout.strip()
        self.assertTrue(c)
        self.git('reset', '-q', '--hard', c)
        self.refused()
        self.git('reset', '-q', '--hard', head)
        self.commit('.gitattributes', '*.md -diff\n', 'attributes')
        self.commit('NOTES.md', 'read me\n', 'notes')
        self.git('config', 'log.showRoot', 'false')
        self.git('config', 'log.showSignature', 'true')
        out = self.push()[1]
        self.assertIn('+read me', out)
        self.assertIn('+one', out)

    def test_published_before_us(self):
        """what the destination already has isn't new, even if this clone never saw it"""
        self.git('config', '--unset', 'core.hooksPath')
        other = os.path.join(self.d, 'other')
        code = re.search(r'ANT_PUSH_READ=(\w+)', self.push()[1]).group(1)
        self.assertEqual(self.push(ANT_PUSH_READ=code)[0], 0)
        sh('git', 'clone', '-q', '-b', 'main', self.remote, other, cwd=self.d)
        with open(os.path.join(other, 'NOTES.md'), 'w') as fh:
            fh.write(self.NOTE)
        for a in (('add', '-A'), ('commit', '-qm', 'old'), ('push', '-q')):
            sh('git', '-c', 'user.name=t', '-c', 'user.email=t@t', *a, cwd=other)
        sh('git', 'fetch', '-q', self.remote, 'main:theirs', cwd=self.repo)      # (built on it, then its ref lost)
        self.git('checkout', '-q', 'theirs')
        self.commit('c.txt', 'mine\n', 'mine')
        self.git('branch', '-D', 'theirs')
        rc, out = self.push('HEAD:refs/heads/topic')
        self.assertIn('+mine', out)
        self.assertNotIn('NOT PUBLISHABLE', out)

    def test_rewritten_address(self):
        """git has already rewritten the address it pushes to: asking it through the rules again could ask another"""
        self.git('config', 'url.%s.insteadOf' % os.path.join(self.d, 'elsewhere'), self.remote)
        r = subprocess.run([sys.executable, '-I', os.path.join(ROOT, 'publish', 'push.py'), '--hook', self.repo, '--profile',
                            'plain', 'origin', self.remote], input='refs/heads/main %s refs/heads/main %s\n' % (
                                self.git('rev-parse', 'HEAD').stdout.strip(), '0' * 40), capture_output=True, text=True, env=self.env)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('insteadOf', r.stderr)

    def test_ref_name_and_local_attributes(self):
        code = re.search(r'ANT_PUSH_READ=(\w+)', self.push()[1]).group(1)
        self.assertEqual(self.push(ANT_PUSH_READ=code)[0], 0)
        os.mkdir(os.path.join(self.d, 'secret-42'))
        self.assertIn('branch or tag name', self.push('main:refs/heads/secret-42')[1])    # (nothing new but its name)
        with open(os.path.join(self.repo, '.git', 'info', 'attributes'), 'w') as fh:
            fh.write('*.txt -diff\n')
        self.commit('b.txt', 'two\n', 'second')
        self.assertIn('info/attributes', self.push()[1])
        self.assertEqual(self.has(), ['refs/heads/main'])

    def test_hooks_in_the_tree(self):
        self.git('config', 'core.hooksPath', '.githooks')
        self.assertFalse(push.install(self.repo, 'plain'))
        self.assertFalse(os.path.exists(os.path.join(self.repo, '.githooks')))

    def test_delete(self):
        code = re.search(r'ANT_PUSH_READ=(\w+)', self.push('main', 'main:gone')[1]).group(1)
        self.assertEqual(self.push('main', 'main:gone', ANT_PUSH_READ=code)[0], 0)
        self.assertEqual(self.push('--delete', 'gone')[0], 0)
        self.assertEqual(self.has(), ['refs/heads/main'])

    def test_long(self):
        self.commit('big.c', 'int x;\n' * 4000, 'big')
        self.commit('NOTES.md', 'read me\n', 'notes')
        out = self.push()[1]
        self.assertIn('+read me', out)
        self.assertNotIn('+int x;', out)
        with open(os.path.join(self.repo, '.git', 'push-diff.txt')) as fh:
            self.assertEqual(fh.read().count('+int x;'), 4000)


class Notes(unittest.TestCase):
    """publish/notes.py: a release page's title and notes, before they are up"""
    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.p = os.path.join(self.d, 'proj')
        os.mkdir(self.p)
        os.mkdir(os.path.join(self.d, 'secret-42'))
        sh('git', 'init', '-q', cwd=self.p)

    def tearDown(self):
        shutil.rmtree(self.d)

    def run_notes(self, title, text, *a):
        f = os.path.join(self.d, 'notes.md')
        with open(f, 'w') as fh:
            fh.write(text)
        r = subprocess.run([sys.executable, '-I', os.path.join(ROOT, 'publish', 'notes.py'), '--profile', 'plain', '--project',
                            self.p, '--title', title, f, *a], capture_output=True, text=True, cwd=self.d,
                           env=dict(os.environ, ANT_PUBLIC_REPOS=os.devnull))
        return r.returncode, r.stdout + r.stderr

    def test_draft(self):
        self.assertEqual(self.run_notes('Game 1.0', 'New: a map. Saves are in your home folder.\n')[0], 0)
        self.assertIn('title: ', self.run_notes('Game: the zip le\x61ked an e-mail', 'New: a map.\n')[1])
        self.assertIn('notes: ', self.run_notes('Game 1.0', 'The first file c\x61rried build-folder names.\n')[1])
        self.assertNotEqual(self.run_notes('Game 1.0', '\n')[0], 0)

    def test_folder_name(self):
        text = 'Saves are in ~/.local/share/secret-42.\n'
        self.assertEqual(self.run_notes('Game 1.0', text)[0], 1)
        self.assertEqual(self.run_notes('Game 1.0', text, '--says', 'secret-42')[0], 0)


class Projects(unittest.TestCase):
    """the private projects beside this one, by folder name"""
    def setUp(self):
        self.d = tempfile.mkdtemp()
        for n in (TD6, 'penguins-native', 'mine-native', 'Games', 'notes'):
            os.mkdir(os.path.join(self.d, n))

    def tearDown(self):
        shutil.rmtree(self.d)

    def test_names(self):
        names = audit.project_names(self.d, ['mine-native'], ['penguins-native'])
        self.assertEqual(names, [TD6])          # (own, public and plain words left out)
        prof = audit.with_projects(profiles.get('plain'), names)
        p = lambda t, **k: audit.check('src/a.c', t, prof, **k)[0]
        self.assertTrue(p(b'(see ' + TD6.encode() + b')'))
        self.assertTrue(p(b'see ...' + TD6.encode()))
        self.assertTrue(p(b'MZ\\x00\\x00' + TD6.encode('utf-16-le') + b'\\x00\\x00'))   # (UTF-16)
        self.assertEqual(p(b'see penguins-native.docs'), [])
        self.assertTrue(p(b'_' + TD6.encode() + b'_'))
        self.assertTrue(p(b'\\x1a\\x00' + TD6.encode('utf-16-le') + b'X\\x00'[:0] + b'\\x00\\x00'))
        self.assertTrue(p(b'\x00' + TD6.encode() + b'\x00'))              # (in a binary too)
        self.assertEqual(p(b'(see ' + TD6.encode() + b')', history=True), [])   # (trees only)
        self.assertEqual(p(b'see penguins-native and ' + TD6.encode() + b'2'), [])
        self.assertEqual(audit.check('third_party/x/a.c', TD6.encode(), prof)[0], [])
        with self.assertRaises(OSError):
            audit.project_names(os.path.join(self.d, 'missing'))

    def test_public_twin(self):
        """a folder whose own repo is private but whose public-export clone is public (AntStation-Toolkit)"""
        t = os.path.join(self.d, 'kit-toolkit'); w = os.path.join(t, 'work', 'public', 'Kit')
        os.makedirs(w); sh('git', 'init', '-q', cwd=t); sh('git', 'init', '-q', cwd=w)
        sh('git', 'remote', 'add', 'origin', 'https://github.com/o/kit-toolkit-int' + 'ernal.git', cwd=t)
        self.assertIn('kit-toolkit', audit.project_names(self.d, ['mine-native'], ['penguins-native']))
        sh('git', 'remote', 'add', 'origin', 'https://github.com/o/Kit.git', cwd=w)
        os.symlink(t, os.path.join(self.d, 'old-kit'))
        self.assertIn('kit-toolkit', audit.project_names(self.d, ['mine-native'], ['penguins-native', 'Kit'], 'x'))
        n = audit.project_names(self.d, ['mine-native'], ['penguins-native', 'Kit'], 'o')
        self.assertNotIn('kit-toolkit', n); self.assertNotIn('old-kit', n)
        os.symlink(os.path.join(self.d, TD6), os.path.join(self.d, 'Kit'))       # (a public-named link)
        self.assertIn(TD6, audit.project_names(self.d, ['mine-native'], ['penguins-native', 'Kit'], 'o'))
        self.assertEqual(audit.gh_remote('https://notgithub.com/o/Kit.git'), None)
        self.assertEqual(audit.gh_remote('ssh://git' '@github.com:22/O/Kit.git'), ('o', 'kit'))

    def test_remotes(self):
        os.environ.pop('ANT_PUBLIC_REPOS', None)
        d = os.path.join(self.d, 'r'); os.mkdir(d); sh('git', 'init', '-q', cwd=d)
        self.assertEqual(audit.public_repos(d), [])                     # (no GitHub remote)
        sh('git', 'remote', 'add', 'upstream', 'https://example.org/github-backups/y.git', cwd=d)
        self.assertEqual(audit.public_repos(d), [])                     # (no GitHub host)
        sh('git', 'remote', 'add', 'origin', 'https://notgithub.com/x/y.git', cwd=d)
        self.assertEqual(audit.public_repos(d), [])
        sh('git', 'remote', 'add', 'a', 'https://GitHub.com/one/y.git', cwd=d)
        sh('git', 'remote', 'add', 'b', 'git@ssh.github.com:two/y.git', cwd=d)
        self.assertIsNone(audit.public_repos(d))                        # (two owners, origin not GitHub: stop)
        sh('git', 'remote', 'remove', 'b', cwd=d); sh('git', 'remote', 'add', 'c', 'git+ssh://git' '@github.com/two/y.git', cwd=d)
        self.assertIsNone(audit.public_repos(d))                        # (a +ssh scheme is read too)
        os.symlink(os.path.join(self.d, 'gone'), os.path.join(self.d, 'old-link'))
        os.symlink(os.path.join(self.d, 'mine-native'), os.path.join(self.d, 'old-name1'))   # (a former name)
        os.symlink(os.path.join(self.d, 'penguins-native'), os.path.join(self.d, 'old-name2'))   # (a public one's)
        os.symlink(os.path.join(self.d, TD6), os.path.join(self.d, 'old-name3'))   # (a private one's: still private)
        self.assertEqual(audit.project_names(self.d, ['mine-native'], ['penguins-native']), ['old-name3', TD6])


class Xna(unittest.TestCase):
    def test_assembly_by_content(self):
        self.assertTrue(probs('lib/tool.txt', fake_pe(True), 'xna'))
        self.assertEqual(probs('lib/tool.txt', fake_pe(False), 'xna'), [])   # (a native PE: not by content)
        import struct
        short = bytearray(fake_pe(True))                    # the CLR entry past a short optional header
        struct.pack_into('<H', short, 0x80 + 20, 96)
        self.assertEqual(probs('lib/tool.txt', bytes(short), 'xna'), [])

    def test_packages_and_assets(self):
        for head in (b'LIVE', b'CON ', b'PIRS', b'XNBw\x05\x01', b'XNBa\x05\x00', b'XNBi\x05\x00', b'XNB5\x05\x00', b'WBND', b'SDBK',
                     b'XGSF', bytes.fromhex('3026b2758e66cf11a6d900aa0062ce6c')):
            self.assertTrue(probs('data/x.txt', head + b'\0' * 64, 'xna'), head)

    def test_names(self):
        for name in ('Content/a.xnb', 'Content/w.xwb', 'Content/s.xsb', 'Content/g.xgs', 'Content/v.wmv', 'Game.exe'):
            self.assertTrue(probs(name, b'x', 'xna'), name)
        for name in ('assets/icon.png', 'assets/Font.spritefont', 'assets/beep.wav', 'data/table.bin'):
            self.assertEqual(probs(name, b'x', 'xna'), [], name)


class Export(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.repo = os.path.join(self.tmp, 'repo')
        os.makedirs(os.path.join(self.repo, 'src'))
        os.makedirs(os.path.join(self.repo, 'tools'))
        files = {'src/a.c': 'int x;\n', 'CLAUDE.md': 'private\n', 'tools/export.sh': 'x\n',
                 'DESIGN.md': 'by %s\nkeep\nsee ~/Dev%s/foo\ntimed on the Win' ' Max\nin xr' 'evive\n' % (NAME, 'Work'), 'NOTES.md': 'ok\n'}
        for p, t in files.items():
            with open(os.path.join(self.repo, p), 'w') as fh:
                fh.write(t)
        for c in (('git', 'init', '-q'), ('git', 'add', '-A'),
                  ('git', '-c', 'user.name=t', '-c', 'user.email=t@t', 'commit', '-qm', 'x')):
            sh(*c, cwd=self.repo)
        self.out = os.path.join(self.tmp, 'pub')

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def run_export(self, *extra):
        return sh(sys.executable, os.path.join(ROOT, 'publish', 'export.py'), '--profile', 'plain',
                  '--out', self.out, *extra, cwd=self.repo)

    def test_fails_untouched(self):
        r = self.run_export()   # DESIGN.md has the first name
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertFalse(os.path.exists(self.out))

    def test_export(self):
        os.makedirs(self.out)
        sh('git', 'init', '-q', cwd=self.out)
        with open(os.path.join(self.out, 'stale.txt'), 'w') as fh:
            fh.write('old')
        r = self.run_export('--exclude', 'tools/export.sh', '--scrub', 'DESIGN.md', '--no-history')
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        got = sorted(os.listdir(self.out))
        self.assertEqual(got, ['.git', 'DESIGN.md', 'NOTES.md', 'src'])
        with open(os.path.join(self.out, 'DESIGN.md')) as fh:
            self.assertEqual(fh.read(), 'by the maintainer\nkeep\n')
        with open(os.path.join(self.out, '.git', 'hooks', 'pre-push')) as fh:      # (its pushes are checked)
            self.assertIn('push.py --hook ' + self.out, fh.read().replace("'", ''))


class Submodule(unittest.TestCase):
    """a toolkit's AntTools submodule: kept in its public copy only from the public repository"""
    def link(self, url):
        tmp = tempfile.mkdtemp()
        try:
            for c in (('git', 'init', '-q'),):
                sh(*c, cwd=tmp)
            with open(os.path.join(tmp, '.gitmodules'), 'w') as fh:
                fh.write('[submodule "anttools"]\n\tpath = third_party/anttools\n\turl = %s\n' % url)
            sha = 'ab' * 20
            sh('git', 'update-index', '--add', '--cacheinfo', '160000,%s,third_party/anttools' % sha, cwd=tmp)
            sh('git', 'add', '.gitmodules', cwd=tmp)
            sh('git', '-c', 'user.name=t', '-c', 'user.email=t@t', 'commit', '-qm', 'x', cwd=tmp)
            sys.path.insert(0, os.path.join(ROOT, 'publish'))
            import export
            return export.anttools_link(tmp, 'HEAD', 'third_party/anttools'), sha
        finally:
            shutil.rmtree(tmp, ignore_errors=True)

    def test_public_kept(self):
        for url in ('https://github.com/AntAir267/AntTools.git', 'git@github.com:AntAir267/AntTools.git'):
            got, sha = self.link(url)
            self.assertEqual(got, sha, url)

    def test_private_left_out(self):
        got, _ = self.link('git@github.com:AntAir267/AntTools-int' 'ernal.git')
        self.assertIsNone(got)


if __name__ == '__main__':
    unittest.main()
