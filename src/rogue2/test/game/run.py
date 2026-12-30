"""ゲーム丸ごとの試験を並列で回す。使い方: python3 -B run.py 出力先 [-n ゲーム数] [-j 並列数] [-s 最初の種] [種類...]

種類: text score args name old seed again play local size same screen state fail power corrupt nomem (書かなければ全部)
失敗した分は、作業用のディレクトリーを残して、同じことをするコマンドを出す
(dir の下の prev/ が始める前のセーブとスコア。それに戻してから打つ)。
"""
import argparse, base64, os, random, re, shlex, shutil, struct, sys, tempfile, zlib
import concurrent.futures as cf
import subprocess

ap = argparse.ArgumentParser()
ap.add_argument('out')
ap.add_argument('-n', type=int, default=300)
ap.add_argument('-j', type=int, default=os.cpu_count())
ap.add_argument('-s', type=int, default=1)
ap.add_argument('kinds', nargs='*')
A = ap.parse_args()
OUT = os.path.abspath(A.out)
# build/ はホストと共有しているディスクで、消した直後の作り直しが失敗することがあるので使わない
WORK = os.path.join(tempfile.gettempdir(), 'rogue2-test-game')
ENV = dict(os.environ, ASAN_OPTIONS='exitcode=99:abort_on_error=0', UBSAN_OPTIONS='print_stacktrace=1', TZ='UTC')
for k in ('HOME', 'USER', 'ROGUEOPTS'):         # Human68k と同じく、環境変数は無い
    ENV.pop(k, None)
ALL = ('ROGUE2.SAV', 'ROGUE2.TMP', 'ROGUE2.BAK')


class Bad(Exception):
    pass


class R:
    pass


def games(d):
    """セーブとスコアのファイル。-p を付けると ROGUE2 ではない名前になる"""
    return sorted(f for f in os.listdir(d) if f[-4:] in ('.SAV', '.TMP', '.BAK', '.SCO', '.SCT'))


def run(d, ok=(0,), opts=None, **kw):
    """1 回動かす。落ちた、終わらない、画面を片付けていない、はここで失敗にする"""
    prev = os.path.join(d, 'prev')              # やり直せるように、始める前のファイルを取っておく
    shutil.rmtree(prev, ignore_errors=True)
    os.makedirs(prev)
    for f in games(d):
        shutil.copy(os.path.join(d, f), prev)
    cmd = [os.path.join(OUT, 't_game'), 'dir=' + d] + ['%s=%s' % (k, v) for k, v in kw.items()]
    try:
        p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=150,
                           env=dict(ENV, ROGUEOPTS=opts) if opts else ENV)
    except subprocess.TimeoutExpired:
        raise Bad('終わらない: ' + shlex.join(cmd))
    r = R()
    r.rc, r.out = p.returncode, p.stdout.decode('cp932', 'replace')
    m = re.search(r'END (\w+) restored (-?\d+) gold (-?\d+) cmds (-?\d+) keys (-?\d+) level (-?\d+) max (-?\d+) io (-?\d+)', r.out)
    r.how = m.group(1) if m else None
    if m:
        r.restored, r.gold, r.cmds, r.keys, r.level, r.max, r.io = map(int, m.groups()[1:])
    r.cmd = ('ROGUEOPTS=%s ' % shlex.quote(opts) if opts else '') + shlex.join(cmd)
    if r.rc not in ok or (r.rc != 77 and not m):
        raise Bad('rc %d: %s\n%s' % (r.rc, r.cmd, r.out[-2500:]))
    return r


def need(x, what, r):
    if not x:
        raise Bad('%s: %s\n%s' % (what, r.cmd, r.out[-600:]))


def fresh(name):
    d = os.path.join(WORK, name)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    os.symlink(os.path.join(OUT, 'mesg_J'), os.path.join(d, 'mesg_J'))
    return d


def copy(src, name):
    d = fresh(name)
    for f in games(src):
        shutil.copy(os.path.join(src, f), d)
    return d


def has(d):
    return [f[-3:] for f in ALL if os.path.exists(os.path.join(d, f))]


def saved(d):
    """SAV があり、書きかけが無い。1 つ前の BAK は残っていてよい (次に続けたときに消える)"""
    return has(d) in (['SAV'], ['SAV', 'BAK'])


def read(d, f='ROGUE2.SAV'):
    with open(os.path.join(d, f), 'rb') as h:
        return h.read()


def write(d, b, f='ROGUE2.SAV'):
    with open(os.path.join(d, f), 'wb') as h:
        h.write(b)


PROFILES = [
    dict(),                                     # 普通に遊ぶ。たいてい早く死ぬ
    dict(god=1, gift=1, deep=4),
    dict(god=1, gift=1, deep=8),
    dict(god=1, gift=1, deep=2, wiz=1),
    dict(gift=1, deep=2),
    dict(god=1, deep=15),
]
stat = dict(games=0, runs=0, cmds=0, keys=0, deepest=0, died=0, won=0, quit=0, saved=0)


# ---- 乱数のキーで遊び、いろいろな所で切って、続きを何度かつなげる
def t_play(seed, size=False):
    g = random.Random(seed)
    d = fresh('%s%d' % ('size' if size else 'play', seed))
    prof = PROFILES[seed % len(PROFILES)]
    res = []
    for part in range(g.choice([1, 2, 4, 6])):
        kw = dict(prof, seed=seed * 100 + part, cmds=g.choice([5, 60, 300, 900]), noise=g.randrange(2))
        x = g.randrange(6)
        if x < 3:
            kw['hang'] = g.randrange(1, 1500)   # 問いかけや一覧の途中でも切れる
        elif x == 3:
            kw['idle'] = kw['cmds'] // 2
        if seed % 10 == 9:
            kw['win'] = g.randrange(2, 60)
        if size:
            kw.update(cols=g.choice([0, 80, 96, 99, 100, 160]), rows=g.choice([0, 24, 26, 50]), resize=g.choice([20, 200, 2000]), small=1)
        r = run(d, **kw)
        res.append(r)
        need(r.restored == (part > 0), '続きから始まっていない', r)
        if r.how == 'saved':
            need(saved(d), '保存のあとのファイル %s' % has(d), r)
        elif r.how == 'none':                   # 最初の命令より前に切れた新しいゲーム
            need(r.cmds == 0 or (r.cmds == 1 and part == 0), '保存せずに終わった', r)
            need(has(d) == [], '保存しないはず %s' % has(d), r)
            break
        else:                                   # 死んだ、勝った、やめた
            need(has(d) == [], '終わったのにセーブが残った %s' % has(d), r)
            break
    shutil.rmtree(d)
    return res


# ---- 端末の大きさを変えながら遊ぶ。80x24 より小さくもする
def t_size(seed):
    return t_play(seed, True)


# ---- 本体の画面で遊ぶ。telnet で保存して本体で続けるのと、その逆も
def t_local(seed):
    g = random.Random(seed)
    d = fresh('local%d' % seed)
    prof = PROFILES[seed % len(PROFILES)]
    res = []
    for part in range(g.choice([2, 4, 6])):
        # 3 回に 1 回は本体だけ。ほかは telnet と交互
        kw = dict(prof, seed=seed * 100 + part + 50, cmds=g.choice([5, 60, 300, 900]),
                  local=int(seed % 3 == 0 or (seed + part) % 2))
        if g.randrange(2):
            kw['hang'] = g.randrange(1, 1500)
        r = run(d, **kw)
        res.append(r)
        need(r.restored == (part > 0), '続きから始まっていない', r)
        if r.how != 'saved':
            need(has(d) == [], '終わったのにセーブが残った %s' % has(d), r)
            break
        need(saved(d), '保存のあとのファイル %s' % has(d), r)
    # 保存する前と、もう片方で続けたときとで、ゲームの全変数が同じ
    d = fresh('local%d' % seed)
    kw = dict(prof, seed=seed + 7000, cmds=99999, syms=os.path.join(OUT, 'syms'))
    a = run(d, out=d + '/a', ckpt=g.choice([2, 40, 150]), local=seed % 2, **kw)
    res.append(a)
    if a.how == 'saved':
        kw['seed'] += 9000
        c = run(d, out=d + '/b', out2=d + '/z', ckpt=1, nohang=1, local=1 - seed % 2, **kw)
        res.append(c)
        need(c.restored == 1, '続きから始まっていない', c)
        diff(d + '/a', d + '/b', LOOSE, c, 'telnet と本体の間の保存と復元')
    shutil.rmtree(d)
    return res


# ---- 端末の大きさが違っても、途中で変わっても、ゲームの全変数とセーブは同じ。余白はゲームに触らない
def t_same(seed):
    g = random.Random(seed)
    kw = dict(PROFILES[seed % len(PROFILES)], seed=seed + 20000, cmds=99999, ckpt=g.choice([2, 40, 150, 400, 800]),
              syms=os.path.join(OUT, 'syms'))
    res = []
    first = None
    for i, size in enumerate([dict(), dict(cols=160, rows=50), dict(cols=100, rows=24), dict(cols=96, rows=31), dict(cols=80, rows=70), dict(resize=50)]):
        d = fresh('same%d-%d' % (seed, i))
        r = run(d, out=d + '/a', **kw, **size)
        files = {f: read(d, f) for f in games(d)}
        end = r.out[r.out.index('END '):]
        if i == 0:
            first, a, want = d, r, (files, end)
        else:
            need((files, end) == want, '大きさでセーブか終わり方が変わった', r)
            if a.how == 'saved':
                diff(first + '/a', d + '/a', {'home_dir': 'ディレクトリーの名前', 'path': '同じ'}, r, '大きさでゲームが変わった')
            shutil.rmtree(d)
        res.append(r)
    shutil.rmtree(first)
    return res


# ---- 命令待ちのたびに、端末の画面 (地図と余白) があるべき姿か
def t_screen(seed):
    g = random.Random(seed)
    d = fresh('screen%d' % seed)
    kw = dict(PROFILES[seed % len(PROFILES)], seed=seed + 30000, cmds=250, raw=d + '/raw')
    kw.update([dict(cols=160, rows=50), dict(cols=200, rows=70), dict(cols=g.choice([96, 97, 98, 99, 100]), rows=28),
               dict(cols=g.choice([0, 80, 154]), rows=g.choice([0, 24, 65]), resize=g.choice([30, 300]), small=1)][seed % 4])
    if seed % 5 == 0:
        kw.update(god=1, gift=2)                # 右の欄に入りきらない数を持つ
    r = run(d, **kw)
    here = os.path.dirname(os.path.abspath(__file__))
    # check_draw.py は両方にある。rogue2 のほうを先に
    env = dict(ENV, PYTHONPATH=os.pathsep.join([here + '/../vt', here + '/../../../trogue/test']))
    p = subprocess.run([sys.executable, '-B', here + '/check_screen.py', d + '/raw'], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    m = re.match(r'(\d+) 画面 \(右の欄 (\d+)、うち短い形 (\d+)、下の欄 (\d+)、小さくした (\d+)、入りきらない (\d+)、気づく前に戻った (\d+)', p.stdout.decode())
    if p.returncode or not m:
        raise Bad('画面が違う: %s\n%s' % (r.cmd, p.stdout.decode()[-1500:]))
    for k, n in zip(('screens', 'side', 'short', 'log', 'small', 'more', 'back'), m.groups()):
        shown[k] = shown.get(k, 0) + int(n)
    shutil.rmtree(d)
    return [r]


shown = {}


# ---- 保存した側と読んだ側の全変数を比べ、続けて同じキーで動かした結果も比べる
# 違ってよいもの。理由の無いものは入れない
LOOSE = {
    'home_dir': 'ディレクトリーの名前', 'path': '同じ',
    'free_list': '空きの番地', 'spare_objects': '空きの番地', 'spare_used': '空き',
    'rntb': '乱数', 'fptr': '乱数', 'rptr': '乱数', 'rand_state': '乱数', 'end_ptr': '乱数',
    'msg_line': '次のキーで消える文章', 'msg_cleared': '同じ', 'msg_col': '同じ',
    'color_str': '番地。中身は names の行で比べる', 'fruit': '同じ', 'nick_name': '同じ',
    'id_potions': '番地が混じる。中身は id_potions.N の行で比べる', 'po_title': '同じ。後ろにごみが残る',
    'id_scrolls': '同じ', 'id_wands': '同じ', 'id_rings': '同じ', 'id_weapons': '同じ', 'id_armors': '同じ',
    'hit_message': '空になったあとのごみ。文字列としては names の行で比べる', 'hunger_str': '同じ',
    'io_mode': '保存と復元の途中だけ使う', 'keep_name': '復元した名前の置き場', 'keep_fruit': '同じ', 'keep_color': '同じ',
    'r_de': '階を作る間だけ使う', 'random_rooms': '階を作る間だけ使う。階の初めに元の並びへ戻る',
    'again_seed': '階を作る間だけ使う。階の初めに入れ直す', 'first_visit': '同じ',
    'io_version': '保存と復元の途中だけ使う',
    'rooms_visited': '階を作る間だけ使う。使う前に 0 になる',
    'mon_disappeared': '怪物が動く間だけ使う。使う前に 0 になる', 'bent_passage': '1 歩ごとに 0 になる',
    'ri_title': 'id_rings.N などの行で比べる。後ろにごみが残る', 'sc_title': '同じ', 'wa_title': '同じ',
    'row': 'rand_around が 1 回目の呼び出しで入れ直す', 'col': '同じ', 't_pos': '並べ替えの種',
    'descs': '一覧を出す間だけ使う', 'dlist': '同じ',
    'is_prompt': '余白に残すかどうか (margin.c)。ゲームの一部ではないので保存しない。次の message() で入れ直す',
    'save_ready': '復元したら、最初のキーを待たずに 1', 'interrupted': '毎回 0 に戻る',
}


def parse(path):
    v = {}
    with open(path, encoding='cp932', errors='replace') as h:
        for ln in h:
            k, _, x = ln.rstrip('\n').partition(' ')
            if k == 'var':
                k, _, x = x.partition(' ')
                k = 'var ' + k
            v[k] = x
    return v


SAME_GAME = {'home_dir': 'ディレクトリーの名前', 'path': '同じ', 'interrupted': '切った方だけループの頭を 1 回多く通り、0 に戻る'}


def diff(a, b, loose, r, what):
    a, b = parse(a), parse(b)
    bad = []
    for k in sorted(set(a) | set(b)):
        if a.get(k) != b.get(k) and not (k.startswith('var ') and re.sub(r'\.\d+$', '', k[4:]) in loose):
            bad.append('%s\n   A %s\n   B %s' % (k, (a.get(k) or '-')[:300], (b.get(k) or '-')[:300]))
    if bad:
        raise Bad('%s: %d か所違う: %s\n%s' % (what, len(bad), r.cmd, '\n'.join(bad[:12] if len(bad) < 4 else [' '.join(x.split('\n')[0] for x in bad), *bad[:3]])))


def t_state(seed):
    g = random.Random(seed)
    prof = dict(PROFILES[1 + seed % 5])
    kw = dict(prof, seed=seed + 5000, cmds=99999, ckpt=g.choice([2, 40, 150, 400, 800]), syms=os.path.join(OUT, 'syms'))
    d, e = fresh('stateA%d' % seed), fresh('stateB%d' % seed)
    a = run(d, out=d + '/a', **kw)
    if a.how != 'saved':
        shutil.rmtree(d), shutil.rmtree(e)
        return []                               # ckpt までに死んだ
    b = run(e, out=e + '/a', out2=e + '/z', nohang=1, **kw)     # 切らずに続けたもの
    diff(d + '/a', e + '/a', SAME_GAME, b, '同じ種なのに違う')
    kw.update(ckpt=1, seed=seed + 9000)
    c = run(d, out=d + '/b', out2=d + '/z', nohang=1, **kw)     # 続きから
    need(c.restored == 1 or c.how, '復元', c)
    diff(d + '/a', d + '/b', LOOSE, c, '保存と復元')
    if os.path.exists(e + '/z') != os.path.exists(d + '/z'):
        raise Bad('続きの終わり方が違う: ' + c.cmd)
    if os.path.exists(e + '/z'):
        diff(e + '/z', d + '/z', LOOSE_AFTER, c, '続けたあと')
    shutil.rmtree(d), shutil.rmtree(e)
    return [a, b, c]


LOOSE_AFTER = {k: v for k, v in LOOSE.items() if v != '乱数'}


# ---- 書き込みの失敗と停電。番号はファイルを変える操作 (開く、書く、閉じる、消す、改名) の通し番号
def base(seed, bak):
    """SAV だけがあるディレクトリー。bak なら、もう一度続けて遊んで BAK がある状態にはせず、そのまま"""
    d = fresh('base%d' % seed)
    r = run(d, seed=seed, cmds=60, god=1, gift=1, deep=5)
    need(r.how == 'saved', '土台が作れない', r)
    return d


def points(n, g, many):
    return sorted(set(list(range(1, 9)) + list(range(max(1, n - 12), n + 1)) + [g.randrange(1, n + 1) for _ in range(many)]))


def check_alive(d, r, what):
    """続きから始められること"""
    c = run(d, seed=7, cmds=0, god=1)
    need(c.restored == 1, '%s のあと、続きが無くなった %s' % (what, has(d)), r)
    need(c.how == 'saved' and saved(d), '%s のあと、続きを保存できない' % what, c)
    return c


def t_fail(arg):
    seed, kw = arg
    kw = dict(kw)
    kind = kw.pop('kind')
    b = os.path.join(WORK, 'base%d' % seed)
    name = '%s%d-%s' % (kind, seed, '-'.join(str(v) for v in kw.values()).replace(' ', '_'))
    d = copy(b, name) if kind != 'new' else fresh(name)
    play = dict(seed=seed + 1, god=1, cmds=6, **kw)
    r = run(d, ok=(77,) if 'dieio' in kw else (0,), **play)
    if kind == 'new' and not has(d):
        need('dieio' in kw or r.how == 'saved', '新しいゲームの保存', r)       # 切断中の失敗。前のセーブは元から無い
    elif kind == 'new' and 'dieio' in kw and has(d) == ['TMP']:
        c = run(d, seed=7, cmds=0, god=1)       # 書きかけ。完全なら続き、だめなら新しいゲーム
        return [r, c]
    else:
        check_alive(d, r, name)
    shutil.rmtree(d)
    return [r]


def fail_jobs(g, kinds):
    jobs = []
    for seed in (11, 12):
        b = base(seed, 0)
        n = run(copy(b, 'count'), seed=seed + 1, god=1, cmds=6).io
        m = run(fresh('count'), seed=seed + 1, god=1, cmds=6).io
        s = run(copy(b, 'count'), seed=seed + 1, god=1, keys='S   ').io
        if 'fail' in kinds:
            jobs += [(seed, dict(kind='resume', failio=k)) for k in points(n, g, 25)]
            jobs += [(seed, dict(kind='new', failio=k)) for k in points(m, g, 10)]
            # 相手がいるとき: 理由を見せて続ける。そのあと切れて、もう一度保存する
            jobs += [(seed, dict(kind='S', failio=k, keys='S   i  s')) for k in points(s, g, 15)]
        if 'power' in kinds:
            for lost in range(3):
                jobs += [(seed, dict(kind='resume', dieio=k, lost=lost)) for k in points(n, g, 15)]
                jobs += [(seed, dict(kind='new', dieio=k, lost=lost)) for k in points(m, g, 5)]
                # 復元の直後に SAV を BAK に変えられず (1〜3 番目)、SAV が残ったまま保存するときの停電
                jobs += [(seed, dict(kind='resume', failio=f, dieio=k, lost=lost))
                         for f in (1, 2, 3) for k in points(n, g, 5) if k > f]
    return jobs


# ---- 壊れたセーブ
def seal(b):
    """本体の長さと CRC を付け直す。CRC は、版 1 は本体だけ、版 2 からは版の 2 バイトも"""
    ver = b[4:6] if b[4:6] != b'\0\1' else b''
    return b[:8] + struct.pack('>II', len(b) - 16, zlib.crc32(ver + b[16:]) ^ 0xffffffff) + b[16:]


def t_corrupt(arg):
    i, how, name, b = arg
    d = fresh('bad%d' % i)
    write(d, b, name)
    if name == 'ROGUE2.SCO':
        r = run(d, ok=(0, 1), score=1)
        run(d, ok=(0, 1), cmds=300, seed=i)     # 死んで、記録に加える所まで
    elif how.startswith('crc'):
        r = run(d, ok=(0, 1), cmds=120, seed=i, god=1, gift=1, mapchk=0)
        if r.rc == 1:
            need(read(d) == b, 'だめなセーブが変わった', r)
    else:
        r = run(d, ok=(1,), cmds=5)
        need(r.cmds == 0 and r.restored == 0, '断られない ' + how, r)
        need(read(d) == b and saved(d), 'だめなセーブが変わった ' + how, r)
    shutil.rmtree(d)
    return [r]


def corrupt_jobs(g):
    d = fresh('corrupt')
    run(d, seed=3, cmds=60, god=1, gift=1, deep=5)
    b = read(d)
    if seal(b) != b or seal(V1) != V1:
        raise Bad('ヘッダーの形が思っているものと違う')
    jobs = []

    def add(how, x, name='ROGUE2.SAV'):
        jobs.append((len(jobs), how, name, bytes(x)))
    step = max(1, len(b) // 1500)
    for i in list(range(16)) + list(range(16 + g.randrange(step), len(b), step)):
        x = bytearray(b)
        x[i] ^= g.randrange(1, 256)
        add('byte %d' % i, x)
    for n in [0, 1, 4, 15, 16, 17, len(b) - 1] + [g.randrange(len(b)) for _ in range(60)]:
        add('cut %d' % n, b[:n])
    add('longer', b + b'\0')
    for _ in range(800):
        x = bytearray(b)
        for _ in range(g.choice([1, 1, 3, 20])):
            i = g.randrange(16, len(b))
            x[i] = g.choice([0, 1, 0x7f, 0x80, 0xff, g.randrange(256)])
        add('crc', seal(bytes(x)))
    for _ in range(100):
        x = bytearray(V1)
        x[g.randrange(16, len(V1))] = g.randrange(256)
        add('crc', seal(bytes(x)))
    for _ in range(20):
        add('crc cut', seal(b[:g.randrange(16, len(b))]))
    d = fresh('sco')
    for i in range(12):
        run(d, seed=700 + i, cmds=400, deep=20, god=0)
        for f in ALL:
            if os.path.exists(os.path.join(d, f)):
                os.unlink(os.path.join(d, f))
    s = read(d, 'ROGUE2.SCO')
    for _ in range(150):
        x = bytearray(s)
        for _ in range(g.choice([1, 5, 50])):
            x[g.randrange(len(x))] = g.randrange(256)
        add('sco', x[:g.choice([len(x), g.randrange(len(x))])], 'ROGUE2.SCO')
    return jobs


# ---- メモリーが足りなくなる
def t_nomem(seed):
    g = random.Random(seed)
    d = fresh('nomem%d' % seed)
    r = run(d, seed=seed, cmds=800, god=1, gift=1, deep=8, nomem=g.randrange(1, 60))
    if r.how in ('died', 'won', 'quit'):
        return [r]
    need(r.how == 'saved' and saved(d), 'メモリー不足で保存していない', r)
    check_alive(d, r, 'メモリー不足')
    shutil.rmtree(d)
    return [r]


def t_text(_):
    d = fresh('text')
    p = subprocess.run([OUT + '/t_game', 'dir=' + d, 'text=1'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=ENV)
    if p.returncode or b'text ok' not in p.stdout:
        raise Bad('text: ' + p.stdout.decode('cp932', 'replace')[-1500:])
    return []


def t_score(_):
    d = fresh('score')
    r = run(d, score=1)
    need(r.cmds == 0, '-s', r)
    rs = [r, run(d, score=1, local=1)]

    def die():
        for i in range(700, 740):
            r = run(d, seed=i, cmds=400, deep=20, god=0)
            rs.append(r)
            for f in ALL:
                if os.path.exists(os.path.join(d, f)):
                    os.unlink(os.path.join(d, f))
            if r.how == 'died':
                return r
        raise Bad('score: 死なない')

    # 書きかけの SCT は捨てて新しく作る。全部そろった SCT は引き継ぐ
    r = die()
    full = read(d, 'ROGUE2.SCO')
    need(len(full) == 110, '得点が 1 件でない', r)
    for cut, want in ((0, 110), (50, 110), (80, 110), (100, 110), (110, 220)):
        os.unlink(os.path.join(d, 'ROGUE2.SCO'))
        write(d, full[:cut], 'ROGUE2.SCT')
        r = die()
        need(os.path.exists(os.path.join(d, 'ROGUE2.SCO')) and len(read(d, 'ROGUE2.SCO')) == want
             and not os.path.exists(os.path.join(d, 'ROGUE2.SCT')), '残った SCT %d バイト' % cut, r)
    shutil.rmtree(d)
    return rs


# ---- 同じシードなら同じ階
floor_count = {}


def count(kind, **kw):
    c = floor_count.setdefault(kind, {})
    for k, n in kw.items():
        c[k] = c.get(k, 0) + n


def floors(path):
    """t_game の floors= の書き出し。[(階, 'new' か 'again', {名前: 中身})]。0 階は持ち物と物の見た目"""
    v = []
    with open(path, encoding='cp932', errors='replace') as h:
        for ln in h:
            k, _, x = ln.rstrip('\n').partition(' ')
            if k == 'level':
                n, how = x.split()
                v.append((int(n), how, {}))
            else:
                v[-1][2][k] = x
    return v


def rooms_only(f):
    """戻っても同じはずのもの (部屋と通路)"""
    return {k: x for k, x in f.items() if k in ('base', 'big') or k.startswith('room.')}


def same_floor(a, b, r, what):
    # お守りは、持っていれば置かれない。両方にあるときだけ比べる
    bad = [k for k in sorted(set(a) | set(b)) if a.get(k) != b.get(k) and not (k == 'amulet' and (k in a) != (k in b))]
    if bad:
        raise Bad('%s: %s: %s\n%s' % (what, ' '.join(bad), r.cmd, '\n'.join(
            '%s\n   A %s\n   B %s' % (k, (a.get(k) or '-')[:300], (b.get(k) or '-')[:300]) for k in bad[:4])))


def check_floors(kind, fs, ref, r):
    """fs の階を、初めての階どうし (ref に足していく) と、戻った階の部屋と通路で比べる"""
    seen = set()
    for n, how, f in fs:
        if how == 'new':
            if n in seen:
                raise Bad('%d 階が 2 回とも初めてになっている: %s' % (n, r.cmd))
            seen.add(n)
            if n in ref:
                same_floor(ref[n], f, r, '初めての %d 階が違う' % n)
                count(kind, 初めての階=1)
            ref.setdefault(n, f)
        else:
            same_floor(rooms_only(ref[n]), rooms_only(f), r, '戻った %d 階の部屋と通路が違う' % n)
            count(kind, 戻った階=1, うち大部屋=int('big' in f), 中身も同じ=int(f == {k: ref[n].get(k) for k in f}))


def t_seed(seed):
    """シードは同じで、キーと時刻の種、持ち物、魔除け、保存の区切り、画面だけを変える"""
    g = random.Random(seed)
    s = g.choice([0, 1, 0x7fffffff, 1234]) if seed % 10 == 0 else g.randrange(1 << 31)
    ref, res = {}, []
    ways = [dict(god=1, deep=40, cmds=300), dict(god=1, gift=1, deep=20, cmds=500), dict(PROFILES[seed % len(PROFILES)], cmds=600),
            dict(god=1, gift=1, deep=25, cmds=400, amulet=g.randrange(1, 60)), dict(god=1, deep=30, cmds=300, local=1),
            dict(god=1, gift=1, deep=25, cmds=60)]
    for i, kw in enumerate(ways):
        d = fresh('seed%d-%d' % (seed, i))
        for part in range(6 if i == 5 else 1):  # 最後の 1 つは、こまかく保存しながら
            args = '-seed %d' % s if part % 2 == 0 else ''
            r = run(d, floors=d + '/f', args=args, seed=seed * 100 + i * 10 + part + 40000, **kw)
            res.append(r)
            need(r.restored == (part > 0), '続きから始まっていない', r)
            if r.how != 'saved':
                break
        fs = floors(d + '/f')
        need([x[:2] for x in fs[:2]] == [(0, 'new'), (1, 'new')], '最初の階の書き出し', r)
        check_floors('seed', fs, ref, r)
        shutil.rmtree(d)
    # シードが違えば違う。-seed が無ければ時刻で決まる
    for i, args in enumerate(['-seed %d' % ((s + 1) & 0x7fffffff), '-seed %d' % (s ^ 0x40000000), '']):
        d = fresh('seed%d-x%d' % (seed, i))
        r = run(d, floors=d + '/f', args=args, seed=seed * 100 + 40000, god=1, deep=40, cmds=60)
        res.append(r)
        for n, how, f in floors(d + '/f'):
            if how == 'new' and n in ref:
                k = 'base' if n else 'id_'
                need([f[x] for x in sorted(f) if x.startswith(k)] != [ref[n][x] for x in sorted(ref[n]) if x.startswith(k)], 'シードが違うのに %d 階が同じ' % n, r)
        shutil.rmtree(d)
    return res


# 大部屋 (1 階ぶんの 1 部屋) になる階のあるシード。1000 階に 1 つしか無いので、探しておいた
BIG = [(661, 6), (275, 7), (236, 8), (257, 8)]


def again_jobs(g):
    return [(s, n, i) for s, n in BIG for i in range(4)] + [(g.randrange(1 << 31), 0, 0) for _ in range(max(20, A.n // 6))]


def t_again(arg):
    """降りたり上ったりする。途中で保存もする"""
    s, big, i = arg
    d = fresh('again%d-%d' % (s, i))
    res = []
    for part in range(3):
        r = run(d, floors=d + '/f', args='-seed %d' % s, seed=s % 100000 + i * 10 + part, god=1, gift=1, deep=60, up=44, cmds=250)
        res.append(r)
        if r.how != 'saved':
            break
    ref = {}
    check_floors('again', floors(d + '/f'), ref, r)
    if big and big in ref:
        need('big' in ref[big], '%d 階が大部屋でない (元の作りが変わったら BIG を探し直す)' % big, r)
    shutil.rmtree(d)
    return res


# ---- 引数、名前、版 1 のセーブ
def said(d):
    """画面に出したもの (raw= の記録) を文字にする"""
    return read(d, 'raw').decode('cp932', 'replace')


def files(d):
    return {f: read(d, f) for f in games(d)}


def refuse(d, args, words, what):
    """始めずに、理由を出して終わる。ファイルは何も変わらない"""
    was = files(d)
    r = run(d, ok=(1,), args=args, raw=d + '/raw', cmds=5)
    need(r.cmds == 0 and r.keys == 0 and r.restored == 0, '始まった: ' + what, r)
    need(files(d) == was, 'ファイルが変わった: ' + what, r)
    for w in words:
        need(w in said(d), '「%s」が出ない: %s: %s' % (w, what, said(d)), r)
    return r


def t_args(_):
    d = fresh('args')
    rs = [run(d, args='-seed 1234', cmds=20, god=1)]
    need(has(d) == ['SAV'], '土台', rs[0])
    save = read(d)
    empty = fresh('args0')
    for bad in ('-seed', '-seed ""', '-seed -1', '-seed abc', '-seed 12x', '-seed 2147483648', '-seed 4294967296', '-seed 99999999999999999999',
                '-seed 0x10', '-seed +5', '-seed=5', '-seedx 5', '-p', '-p ""', '-p ABCDEFGHI', '-p a.b', '-p a/b', '-p ../x', '-p a-b', '-p a_b',
                '-p あ', '-p con', '-p AUX', '-p nul', '-p Prn', '-p lpt1', '-p COM2', '-p clock', '-p rogue2', '-p ROGUE', '-p readme',
                '-seed 1234 -p aux', '-p taro -seed x'):
        for e in (d, empty):
            rs.append(refuse(e, bad, ['使い方'], bad))
    # シードの食い違い。続きが SAV、TMP、BAK のどれに残っていても、何も変えない
    for ext in ('SAV', 'TMP', 'BAK'):
        e = fresh('args' + ext)
        write(e, save, 'ROGUE2.' + ext)
        for n in (1233, 0, 0x7fffffff):
            rs.append(refuse(e, '-seed %d' % n, ['シードは 1234 です', '(-seed は %d)' % n, 'ROGUE2.'], ext))
        r = run(e, args='-seed 1234', cmds=3, god=1)
        need(r.restored == 1 and saved(e), '同じシードなのに続かない ' + ext, r)
        rs.append(r)
    # あいさつと v。名前もシードもいちばん長いとき (raw は、端末に送ったままの並び)
    for n in (0, 0x7fffffff):
        for args, opts in (('', None), ('-p Abcdefg8', None), ('', 'name=' + 'N' * 29), ('', 'name=' + 'N' * 20)):
            e = fresh('argsv')
            r = run(e, opts=opts, args='-seed %d %s' % (n, args), cmds=1, raw=e + '/raw')
            need('(シード %d)' % n in said(e), 'あいさつにシードが無い', r)
            r2 = run(e, opts=opts, args=args, keys='v ', raw=e + '/raw')
            need('(シード %d)' % n in said(e), 'v にシードが無い', r2)
            rs += [r, r2]
    # スコアを見るだけのとき
    rs.append(run(empty, score=1, args='-seed 5 -p taro'))
    need(games(empty) == [], '-s で書いた', rs[-1])
    return rs


def t_name(_):
    d = fresh('name')
    rs = []

    def play(who, seed, **kw):
        """who のファイルだけが変わること"""
        was = files(d)
        r = run(d, args='-p ' + who if who else '', seed=seed, **dict(dict(god=1, cmds=40), **kw))
        rs.append(r)
        mine = (who.upper() or 'ROGUE2') + '.'
        now = files(d)
        for f in set(was) | set(now):
            if not f.startswith(mine) and f[-4:] not in ('.SCO', '.SCT'):
                need(was.get(f) == now.get(f), '%s が他人の %s を変えた' % (who, f), r)
        return r
    for i, who in enumerate(['', 'Taro', 'JIRO', 'A', 'x68000zz']):
        need(play(who, 50 + i).restored == 0, who + ' が続きから始まった', rs[-1])
    need([f for f in games(d) if f.endswith('.SAV')] == ['A.SAV', 'JIRO.SAV', 'ROGUE2.SAV', 'TARO.SAV', 'X68000ZZ.SAV'], 'セーブの名前 %s' % games(d), rs[-1])
    for i, who in enumerate(['taro', '', 'jiro', 'TARO', 'X68000ZZ', 'a']):   # 大文字と小文字は同じ人
        need(play(who, 60 + i).restored == 1, who + ' の続きが無い', rs[-1])
    # 名前は ROGUEOPTS とセーブの中身より -p
    r = play('taro', 70, opts='name=Hanako', out=d + '/o', out2=d + '/z', ckpt=1, nohang=1, syms=os.path.join(OUT, 'syms'))
    need(parse(d + '/o')['names'].split('|')[2] == 'taro', '名前: ' + parse(d + '/o')['names'], r)
    # 違うシードの人がいても、自分のセーブだけを見る
    r = run(d, args='-p saburo -seed 77', cmds=5, god=1)
    rs.append(r)
    need(r.restored == 0 and 'SABURO.SAV' in games(d), '別の名前で新しく始まらない', r)
    # 死ぬと自分のだけが消えて、スコアに -p の名前が載る
    for i in range(40):
        r = play('jiro', 700 + i, god=0, deep=20, cmds=400)
        if r.how == 'died':
            break
    need(r.how == 'died', '死なない', r)
    need([f for f in games(d) if f.startswith('JIRO')] == [], '死んだのに残った %s' % games(d), r)
    need({f[:-4] for f in games(d)} == {'ROGUE2', 'TARO', 'A', 'X68000ZZ', 'SABURO'}, '他人のが消えた %s' % games(d), r)
    e = fresh('name-score')
    shutil.copy(os.path.join(d, 'ROGUE2.SCO'), e)
    rs.append(run(e, score=1, raw=e + '/raw'))
    need('jiro' in said(e), 'スコアに名前が無い', rs[-1])
    return rs


# 版 1 (シードが無かったころ) の本物のセーブ。そのころの t_game で seed=7 god=1 gift=1 deep=10 cmds=41 と遊んで作った。
# 5 階で、1〜10 階のパーティーは済んでいる (次は 12 階)。fit_seed() は両方に合うシードを選ぶ
V1 = zlib.decompress(base64.b64decode(
    'eNrtV11sVEUUPvd2d7lt6Xr7DyHYiSA+QNG2/DRqpFtLSwXRFBKNJFjaYguKKEgVUpLdGQmhxbJSrO+kiTaNEhMUjA2JPgDGpon8+GAD'
    'Nj7YmNoHjS+SmPrN3OX2Lt2yd9tdbWPP5N57Zs75zs/MmbNtXU3pNtII9GBbKOeLP8iLkR5g1bU1m7ZvrJvgDP4ZP8eH+bC3sWHf4WaN'
    'NE0bH6eFAPuAViZsKlRv6FCe/Or9ej+ZGEQFStNDuZRFFZ7v4AyUVtJUQjrtcljQ6b6kEBo13J2C9yh/sUjZSittKoO80V7VyID3yQjN'
    '4aOUltLuKMRUcWmOqJoc6wxxTUU+G1NFW2JFEKE8enhS7mX3RWTTU1GIsqY10Nni0DXIN/63QyWLHo2xv04fpnVWNuVSTlyELwqRQ9Vx'
    'EelRCI+qGYukdwbMesqnl9TZ+WmjvcuGqjRJ6fSAw8IiIMooE5o6fC2ggI3wU3mEz6QnHB6lj3W0mJ6DBw/2xYo5A4hsWm7nvsLhox6I'
    'NdDYrHz46MkYPhbanPuoJs4QFWWIg6JLbOUDdAeVc6I3XM3PynXPh4NYuwqm8ziYDNKX7mpobNr9SnPLnr2vvrbv9f1vvHng4FuHWt9+'
    '5/CRx0qYtgqqZ04DnAEmfAPMYqTHb/ArvAdGB5TR8DfKuubr+qj7Er8qdX3tVUr8PNjTQrHdYMPHFPs+UhS14iRifEEuaH+hbkOH0DSG'
    'GR/iv/Mhxvt4X6hVhpoPwRC/xfi3jH/Kr/NfGe+FZNSCjPGv+WXGB/n3jH/Mf7EEiyG4gjHC+JgNuswvQHoOdaM8XVP6jI9g8RJKGos9'
    'oR2Mn+W3sYIsC7HyJR+VatcZvx2xE2rVGyzZrdAOafYmIMwKA7hraFoq3j7+uXLJLB4i7FQmRL0qWMvFIsyR1UgklIv8IpORQXge19IS'
    'KsmYFScgvvfaurZhC0ux7x90gymWp71fdIjtmBhY7fgZzHow7fVg0IJ8/AJMD0i0IerFTtGFSZ48gqPiiNgs9iIRteA51Q9G1q9oFSeg'
    'uscqIOPkze4fw4PWaRviZfG0eBeTcSK/CIiteI6KdmlVe0QWx3n+CR8NRwrN6DwePnbqq4ghhHlAebsj3deIENx0iBYruAzRjEmdRMq6'
    '84V3dv4G9iHg+E98gPdg4ldFpOx1q8ZE6gIvwbMM3aoFzw/o4VX4roo8YTx/Yu3FyNMv25rq/vLt9WaTjp+mCIFLoyJc5Wx8ZZvwovXZ'
    'Us27ZDkZUdo6bYD2CnAGrrmXmLJQKK2k+cpr79Ge4ExaB9wz4ICWVgx/RoH6wYBH5dmDNlCEi12AuYl4/JQ/YSHDX1Sq4oZH3LcSfDNx'
    '6FmoiwWq9fixlqbQsGL41z9rZ2lQzYQdzEzapBqJR6FhxSzIzEMkadKj9AztXFqLJzdWLtkFy1ZC26M8wjMk+cgtj1bH0jbzHq+Ftld5'
    'hOcpdidXjbXKVrklSfQ9h8iYcswOMqki5jDnXHxBx/iv4wvg5gb1IAVjRhV0Ne5H7jM0dJaS+osXXypySV58M8klmJRKCyZdN9YZs2mf'
    'dNBVD1PjngqLf1Mqk9Bpgi56RGJ9zX2nMVwM5tiJ1MbHJlWi6dqThWRR51KZkv1z3hmWQHyWZRlT1b92vvH2LyDfOrN3PTnnG7+OEqg/'
    '3Ym72wfcDbf3b2YdMJhAjw1OowMyV9kk4tHtbU/kbwUzTj4sgbMxndU5rb/nEo3PnJF21G2aRnwBlx4rZxhfavcvkEA1zPTepvZ8U/O/'
    'UmL6/xNi8zRP8zRPc4+KFa3Ekxx7basj1DZb7VVIaxtmb3zJtVds0wyM/ANS+TUU'))


def t_old(_):
    rs = []
    for i, ext in enumerate(('SAV', 'TMP', 'BAK') * 3):
        d = fresh('old' + ext)
        write(d, V1, 'ROGUE2.' + ext)
        for n in (0, 1234):
            rs.append(refuse(d, '-seed %d' % n, ['古い版', 'シードがありません'], '版 1 に -seed'))
        r = run(d, cmds=0, gseed=1000 + i * 77)
        rs.append(r)
        need(r.restored == 1 and r.level == 5 and saved(d), '版 1 が読めない', r)
        b = read(d)
        need(b[:6] == b'RG2S\0\2' and b[20:] == V1[16:], '版 2 で書き直した中身が、シードのほかも違う', r)
        n = struct.unpack('>i', b[16:20])[0]
        rs.append(refuse(d, '-seed %d' % (n ^ 1), ['シードは %d です' % n], '版 2 にしたあとの食い違い'))
        # 決めたシードで続く。まだ来ていない階は、そのシードで初めから遊んだときと同じ
        r = run(d, args='-seed %d' % n, cmds=150, god=1, deep=60, floors=d + '/f')
        rs.append(r)
        need(r.restored == 1 and r.max > 12, '続かない', r)
        e = fresh('old2' + ext)
        rs.append(run(e, args='-seed %d' % n, cmds=150, god=1, deep=60, floors=e + '/f', seed=5))
        ref = {}
        check_floors('old', floors(e + '/f'), ref, rs[-1])
        for x in floors(d + '/f'):
            if x[1] == 'new' and x[0] in ref:
                same_floor(ref[x[0]], x[2], r, '版 1 から続けた %d 階' % x[0])
                count('old', 続けた先の階=1)
    return rs


def main():
    kinds = A.kinds or ['text', 'score', 'args', 'name', 'old', 'seed', 'again', 'play', 'local', 'size', 'same', 'screen', 'state', 'fail', 'power', 'corrupt',
                        'nomem']
    os.makedirs(WORK, exist_ok=True)
    g = random.Random(A.s)
    fails = 0
    with cf.ThreadPoolExecutor(A.j) as ex:
        for k in kinds:
            if k == 'power' and 'fail' in kinds:
                continue
            jobs = {'text': lambda: [0], 'score': lambda: [0], 'args': lambda: [0], 'name': lambda: [0], 'old': lambda: [0],
                    'seed': lambda: range(A.s, A.s + max(20, A.n // 3)), 'again': lambda: again_jobs(g),
                    'play': lambda: range(A.s, A.s + A.n), 'state': lambda: range(A.s, A.s + A.n),
                    'size': lambda: range(A.s, A.s + A.n), 'same': lambda: range(A.s, A.s + max(12, A.n // 3)),
                    'screen': lambda: range(A.s, A.s + max(12, A.n // 5)),
                    'local': lambda: range(A.s, A.s + max(12, A.n // 3)),
                    'nomem': lambda: range(A.s, A.s + max(10, A.n // 5)),
                    'fail': lambda: fail_jobs(g, kinds), 'power': lambda: fail_jobs(g, kinds),
                    'corrupt': lambda: corrupt_jobs(g)}[k]()
            fn = globals()['t_' + ('fail' if k == 'power' else k)]
            fs = [ex.submit(fn, j) for j in jobs]
            bad = runs = 0
            st = {}
            deep = cmds = keys = 0
            for f in cf.as_completed(fs):
                try:
                    for r in f.result():
                        runs += 1
                        if r.how:
                            st[r.how] = st.get(r.how, 0) + 1
                            deep, cmds, keys = max(deep, r.max), cmds + r.cmds, keys + r.keys
                except Bad as e:
                    bad += 1
                    if bad <= 5:
                        print('NG', k, e, flush=True)
            fails += bad
            print('%s: %d 件 (%d 回) 失敗 %d  命令 %d キー %d 最深 %d 階  %s' % (
                k + ('+power' if k == 'fail' and 'power' in kinds else ''), len(fs), runs, bad, cmds, keys, deep, st), shown if k == 'screen' else floor_count.get(k, ''), flush=True)
    if not fails:
        shutil.rmtree(WORK, ignore_errors=True)
    print('失敗 %d' % fails)
    return fails != 0


sys.exit(main())
