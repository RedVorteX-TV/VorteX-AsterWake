#!/usr/bin/env python3
# The game window's logic without a toolkit, shared by launcher.py (PyQt6) and launcher_gtk.py (GTK 4, libadwaita, controller): the games found (packs and
# game files), their state, the settings files (<ID>.env and settings.env, AppRun's loadenv rules), the game profile's options and recommended rows,
# and the commands that prepare a game.
import os, re, glob, shutil, struct, subprocess
try: import steam_shortcut
except ImportError: steam_shortcut = None

APPDIR = os.environ.get('NX_APPDIR', os.path.dirname(os.path.abspath(__file__)) + '/../../..')
SELF = os.environ.get('NX_SELF', os.path.join(APPDIR, 'AppRun'))
CONF = os.environ.get('NX_CONF', os.path.expanduser('~/.config/asterwake'))
HOME = os.path.expanduser('~')
GAMES = os.path.join(HOME, 'Games')
PACKS = os.path.join(GAMES, 'Asterwake', 'packs')
PE = os.path.join(os.environ.get('XDG_DATA_HOME', os.path.join(HOME, '.local/share')), 'asterwake', 'packer')
ID_RE = re.compile(r'\[([0-9A-Fa-f]{16})\]')

_tid_cache = {}
def nup_title_id(path):
    """The game's title ID (16 upper-case hex digits) or None: from a [title ID] in the file name, else from the NUP's own package table
    (superblock "NUP\\x01", TOC offset at 0x08; TOC "TOC\\x01", package count at 4, packages of 0x40 bytes from 0x30: title ID at 0, kind at 0x18),
    the base's or an update's title ID with its low 12 bits cleared (an update's is the application's + 0x800). Add-on-only files give None."""
    m = ID_RE.search(os.path.basename(path))
    if m: return m.group(1).upper()
    try: st = os.stat(path); key = (path, st.st_size, st.st_mtime)
    except OSError: return None
    if key in _tid_cache: return _tid_cache[key]
    tid = None
    try:
        with open(path, 'rb') as f:
            sb = f.read(0x80)
            if len(sb) == 0x80 and sb[:4] == b'NUP\x01':
                f.seek(struct.unpack_from('<Q', sb, 8)[0]); t = f.read(0x30)
                if len(t) == 0x30 and t[:4] == b'TOC\x01':
                    n = min(struct.unpack_from('<I', t, 4)[0], 256); pk = f.read(0x40 * n)
                    ids = [(pk[0x40 * k + 0x18], struct.unpack_from('<Q', pk, 0x40 * k)[0]) for k in range(len(pk) // 0x40)]
                    ids = sorted((kind, v & ~0xfff) for kind, v in ids if kind in (0, 1))
                    if ids: tid = '%016X' % ids[0][1]
    except OSError: pass
    _tid_cache[key] = tid
    return tid

def nup_name(path):
    """A game's name from its file name: without the [title ID][version] tags and the extension"""
    n = re.sub(r'\s*\[.*$', '', os.path.basename(path))
    return re.sub(r'\.nup$', '', n, flags=re.I) or n

def source():
    d = {}
    try:
        for l in open(os.path.join(APPDIR, 'usr/share/asterwake/source')):
            k, _, v = l.strip().partition(' '); d[k] = v
    except OSError: pass
    return d
SRC = source()

def hosts():
    return {f[len('nxhost_'):] for f in os.listdir(os.path.join(APPDIR, 'usr/bin')) if f.startswith('nxhost_')}

def tsv(path):
    d = {}
    try:
        for l in open(path, encoding='utf-8', errors='replace'):
            p = l.rstrip('\n').split('\t')
            if len(p) >= 2 and p[0] not in d: d[p[0]] = p[1]
    except OSError: pass
    return d

def tsv_rows(path, key):
    try: return [l.rstrip('\n').split('\t') for l in open(path, encoding='utf-8', errors='replace') if l.startswith(key + '\t')]
    except OSError: return []

def pack_dirs():
    out = []
    for root in [GAMES] + glob.glob('/run/media/*/*') + glob.glob('/media/*/*'):
        if not os.path.isdir(root): continue
        base = root.count(os.sep)
        for dp, dn, fn in os.walk(root):
            if dp.count(os.sep) - base >= 5: dn[:] = []
            dn[:] = [x for x in dn if not x.startswith('.') and not x.endswith(('-work', '.new', '.old'))]
            if 'pack.tsv' in fn: out.append(dp); dn[:] = []
    try: out += [l.strip() for l in open(os.path.join(CONF, 'games.list')) if os.path.isfile(os.path.join(l.strip(), 'pack.tsv'))]
    except OSError: pass
    return out

def nup_files():
    out = []
    for root, depth in [(GAMES, 2)] + [(m, 3) for m in glob.glob('/run/media/*/*') + glob.glob('/media/*/*')]:
        for k in range(1, depth + 1): out += glob.glob(os.path.join(root, *(['*'] * k)) + '.nup')
    return out

def games():
    """title ID → {name, pack, chain, nup}: from the packs found (the newest per game) and the game files found"""
    g = {}
    for d in pack_dirs():
        t = tsv(os.path.join(d, 'pack.tsv')); i = t.get('title_id', '').upper()
        if not i: continue
        m = re.search(r'v-([0-9a-f]+)/', t.get('shaders', ''))
        e = {'name': t.get('name', i), 'pack': d, 'chain': m.group(1) if m else None, 'shaders': t.get('shaders'), 'mtime': os.path.getmtime(os.path.join(d, 'pack.tsv'))}
        if i not in g or e['mtime'] > g[i].get('mtime', 0): g.setdefault(i, {}).update(e)
    for f in nup_files():
        i = nup_title_id(f)
        if not i: continue
        e = g.setdefault(i, {})
        e.setdefault('nup', f); e.setdefault('name', nup_name(f))
    for i in leftover_ids(): g.setdefault(i, {}).setdefault('name', i)
    # A game file chosen by hand ("Add a game file", <ID>.nup in CONF) has its card even when it lies outside the folders searched above (~/Downloads,
    # deeper on a card): without one, Prepare had no card to show its progress on and stopped on an exception (nothing seen, the packs folder made)
    for p in glob.glob(os.path.join(CONF, '[0-9A-F]' * 16 + '.nup')):
        try: f = open(p).read().strip()
        except OSError: continue
        if os.path.isfile(f): g.setdefault(os.path.basename(p)[:16], {}).setdefault('name', nup_name(f))
    for i, e in g.items():
        try:
            f = open(os.path.join(CONF, i + '.nup')).read().strip()
            if os.path.isfile(f): e['nup'] = f
        except OSError: pass
    return g

def known_transitions():
    """{(older VK chain, newer VK chain)}: the rows of upstream's dm/gfx/vk_android/vka_known_transitions.tsv the AppImage carries (android/SHADERS.md, "Known transitions")"""
    out = set()
    try:
        for l in open(os.path.join(APPDIR, 'usr/share/asterwake/known_transitions.tsv'), encoding='utf-8'):
            c = l.rstrip('\n').split('\t')
            if not l.startswith('#') and len(c) >= 2 and all(re.fullmatch(r'[0-9a-f]{12}', x) for x in c[:2]): out.add((c[0], c[1]))
    except OSError: pass
    return out
KNOWN = known_transitions()

def lib_header(path):
    """{vk_chain, game, abi} of a dmsh_vk.lib's header (dm/gfx/nvn/dmsh_abi_vk.h: magic "MSVK", format 1; the VK chain at 24, the game at 40, the abi at 116), or None"""
    try:
        with open(path, 'rb') as f: h = f.read(128)
    except OSError: return None
    if len(h) < 128 or h[:8] != b'MSVK\x01\x00\x00\x00': return None
    s = lambda a, n: h[a:a + n].rstrip(b'\0').decode('ascii', 'replace')
    return {'vk_chain': s(24, 16), 'game': s(40, 16), 'abi': s(116, 12)}

def same_abi(i, e):
    """The pack's library has this host's ABI (the replay plays it whatever its version)"""
    h = lib_header(os.path.join(e['pack'], e['shaders'])) if e.get('pack') and e.get('shaders') else None
    return bool(h and SRC.get('abi') and h['abi'] == SRC['abi'] and h['game'].upper() == i)

def kept_library(i, e, chain):
    """The pack's library is of another version that this AppImage plays as it is: its header's VK chain and this AppImage's are a known transition, and its ABI is this
    host's (vka_shader.c lib_load then plays it: "playing version <V>, the same ABI"). The pack is left untouched, so an older AppImage still plays it too"""
    h = lib_header(os.path.join(e['pack'], e['shaders'])) if e.get('pack') and e.get('shaders') else None
    return bool(h and SRC.get('abi') and h['abi'] == SRC['abi'] and h['game'].upper() == i and (h['vk_chain'], chain) in KNOWN)


def tilde(p): return '~' + p[len(HOME):] if p and p.startswith(HOME + '/') else p

# ---- options (the settings dialog). The same keys and meanings as AppRun's settings.env text; AppRun reads <ID>.env first, then settings.env, and the
# first line of a key wins (loadenv/setdef), so here too a key's value is its first line that is not a comment.
# (key, label, help, [(value, text)], default text, the game.tsv key it needs or None)
# The game's language (DM_LANG): the console's codes and their names (android GameLanguage.java), and the system's language as the host maps it (hle_oe.c dm_lang_code)
LANG_CODES = [('en-US', 'English (US)'), ('en-GB', 'English (UK)'), ('ja', 'Japanese / 日本語'), ('fr', 'French / Français'), ('fr-CA', 'French (Canada)'),
              ('de', 'German / Deutsch'), ('it', 'Italian / Italiano'), ('es', 'Spanish / Español (España)'), ('es-419', 'Spanish / Español (Latinoamérica)'),
              ('nl', 'Dutch / Nederlands'), ('pt', 'Portuguese / Português'), ('pt-BR', 'Portuguese (Brazil) / Português (Brasil)'), ('ru', 'Russian / Русский'),
              ('ko', 'Korean / 한국어'), ('zh-Hans', 'Chinese (Simplified) / 简体中文'), ('zh-Hant', 'Chinese (Traditional) / 繁體中文'), ('pl', 'Polish / Polski'), ('th', 'Thai / ไทย')]
def lang_code(tag):
    """the console's code for a system locale or language tag (es_ES.UTF-8 → es), None when the console has none"""
    if not tag: return None
    t = tag.split('.')[0].split('@')[0].replace('_', '-'); p = t.split('-'); lang = p[0].lower(); script = region = ''
    for x in p[1:]:
        if len(x) == 4 and not script and not region: script = x.lower()
        elif len(x) in (2, 3) and not region: region = x.lower()
    if lang in ('ja', 'de', 'it', 'nl', 'ru', 'ko', 'pl', 'th'): return lang
    if lang == 'en': return 'en-US' if region in ('', 'us', 'ca', 'ph') else 'en-GB'
    if lang == 'fr': return 'fr-CA' if region == 'ca' else 'fr'
    if lang == 'es': return 'es' if region in ('', 'es') else 'es-419'
    if lang == 'pt': return 'pt-BR' if region == 'br' else 'pt'
    if lang == 'zh': return 'zh-Hant' if script == 'hant' or (not script and region in ('tw', 'hk', 'mo')) else 'zh-Hans'
    return None
def system_lang(): return lang_code(os.environ.get('LC_ALL') or os.environ.get('LC_MESSAGES') or os.environ.get('LANG'))
def lang_name(code): return dict(LANG_CODES).get(code, code or 'English (US)')
def game_langs(pack):
    """the languages a game ships (game.tsv `languages`), [] when unknown"""
    rows = tsv_rows(gtsv(pack), 'languages') if pack else []
    return rows[0][1].split() if rows and len(rows[0]) > 1 else []

OPTIONS = [
    ('Picture and speed', None),
    ('DM_OPMODE', 'Mode', 'How the game thinks it is played. Docked is heavier.', [('handheld', 'Handheld'), ('docked', 'Docked (TV)')], 'Handheld', None),
    ('DM_GRAPHICS_SCALE', 'Resolution', 'The size the game draws at.', [('2', 'Handheld size (720p)'), ('1', 'Full size')], 'Handheld size (720p)', None),
    ('NX_FPS_CAP', 'Frame rate cap', 'The most frames a second the game may run at.',
     [('0', 'The game decides'), ('20', '20 fps (Donkey Kong Bananza)'), ('30', '30 fps'), ('40', '40 fps'), ('45', '45 fps'), ('60', '60 fps')], 'The game decides', None),
    ('NX_SCENE', '3D resolution', "The size the game draws its 3D scene at, before it is scaled to the screen. Larger is sharper and heavier.",
     [], "The game's own", None),
    # (NX_HOLD60, Hold 60 fps, is left out on purpose: on the Odin 2 Pro Mario Kart World runs 35-40 fps in free roam, so one 1/60 s step a frame
    # played it at about 60 % speed, slow motion; the game's own drop to 30 keeps real speed. settings.env still takes it)
    ('NX_DRS', 'Dynamic resolution', 'The lowest size the game may draw at when busy.',
     [(str(p), f'{p} %' + (' (always full size)' if p == 100 else '')) for p in range(30, 101, 10)], "The game's own range", 'drs_ctl'),
    ('Frame generation (Lossless Scaling)', None),
    ('NX_FRAMEGEN', 'Frame generation', "Made-up frames between the game's frames. Costs GPU time. Needs Lossless.dll (Steam's Lossless Scaling).",
     [('0', 'Off'), ('1', 'On')], 'Off', None),
    ('NX_FRAMEGEN_MULT', 'Frames per game frame', '', [('2', '2x'), ('3', '3x'), ('4', '4x')], '2x', None),
    ('NX_FRAMEGEN_FLOW', 'Motion quality', 'Lower is faster, less exact.', [('25', '25 %'), ('50', '50 %'), ('75', '75 %'), ('100', '100 %')], '75 %', None),
    ('Overlay and window', None),
    ('NX_OVERLAY', 'Performance overlay', 'fps, frame time, temperatures and memory in a corner (MangoHud).', [('0', 'Off'), ('1', 'On')], 'Off', None),
    ('NX_WINDOW', 'Window', '', [('1280x720', 'Window 1280x720'), ('1920x1080', 'Window 1920x1080')], 'Full screen', None),
    ('Game', None),
    ('DM_LANG', 'Game language', 'The language the game is shown in (it keeps to the ones it ships).', LANG_CODES, "The system's language", None),
    ('Memory and device', None),
    ('DM_MEM_FILEBACK', 'RAM saver', "Keeps part of the game's data in a file on the storage instead of in memory.", [('1', 'On'), ('0', 'Off')], 'On', None),
    ('DM_MEM_FILEBACK_KINDS', 'RAM saver moves', '', [('shader,texture', 'Shaders and textures (most saving)'), ('shader', 'Shaders only (fewer writes)')],
     'Shaders and textures', None),
    ('NX_GOVERNOR', 'CPU speed policy', 'Needs the governor helper (see the README).',
     [('schedutil', 'Balanced (schedutil)'), ('performance', 'Always fastest (hotter)'), ('0', "The system's own")], 'Balanced (schedutil)', None),
    ('NX_GPU_SWAP', 'White-screen fix', "Keeps the GPU's memory out of swap while a game runs. Needs the GPU memory helper (see the README).",
     [('0', 'On'), ('1', 'Off')], 'On for an Adreno 830, else off', None),
    ('NX_GAMESCOPE_WSI', "Gamescope's Vulkan layer", 'Game Mode only. It caused GPU faults on the Odin 2.', [('0', 'Off'), ('1', 'On')], 'Off', None),
]
KEY_LINE = re.compile(r'^\s*(#?)\s*([A-Z][A-Z0-9_]*)\s*=(.*)$')

def env_read(path):
    """key → value of the first line that is not a comment (AppRun's loadenv: the text after a '#' is dropped, spaces trimmed)"""
    d = {}
    try:
        for l in open(path, encoding='utf-8', errors='replace'):
            m = KEY_LINE.match(l.split('#', 1)[0] if not l.lstrip().startswith('#') else l)
            if m and not m.group(1) and m.group(2) not in d: d[m.group(2)] = m.group(3).strip()
    except OSError: pass
    return d

def env_write(path, values, header):
    """values: key → value, or None for the default. Edits the file in place: the first line of a key (commented or not) becomes KEY=value, or is
    commented out for the default; any later active line of that key is commented out; a key with no line is appended. Other lines are kept as they are"""
    try: lines = open(path, encoding='utf-8', errors='replace').read().splitlines()
    except OSError: lines = header.splitlines()
    seen = set()
    for n, l in enumerate(lines):
        m = KEY_LINE.match(l)
        if not m or m.group(2) not in values: continue
        k, v = m.group(2), values[m.group(2)]
        if k in seen:
            if not m.group(1): lines[n] = '#' + l.lstrip()
            continue
        seen.add(k)
        if v is None: lines[n] = l if m.group(1) else '#' + l.lstrip()
        elif m.group(1) or m.group(3).split('#', 1)[0].strip() != v: lines[n] = f'{k}={v}'   # (the same value: the line stays, its comment too)
    lines += [f'{k}={v}' for k, v in values.items() if k not in seen and v is not None]
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + '.tmp'; open(tmp, 'w', encoding='utf-8').write('\n'.join(lines) + '\n'); os.replace(tmp, path)

GAME_ENV_HEADER = """# Asterwake settings for one game (the title ID in this file's name). They win over settings.env.
# Written by the game window's Options; lines KEY=VALUE as in settings.env. A line starting with '#' is switched off."""

STEAM_SUFFIX = steam_shortcut.SUFFIX if steam_shortcut else ' (Asterwake)'

GPUMEM = '/etc/asterwake/asterwake-gpumem'
def gpumem_needed():   # the msm GPU driver can swap GPU buffers out and the white-screen fix's helper is not installed (linux/appimage/asterwake-gpumem)
    return os.path.exists('/sys/module/msm/parameters/enable_eviction') and not os.access(GPUMEM, os.X_OK)
def adreno830():   # the GPU the white-screen fix is on by default for (AppRun reads the same device-tree compatible)
    return any('qcom,adreno-4405' in open(f, 'rb').read().decode('latin-1') for f in glob.glob('/sys/firmware/devicetree/base/soc*/gpu*/compatible'))


def in_steam():
    try: return steam_shortcut.shortcut_names() if steam_shortcut else set()
    except Exception: return set()

def shq(s): return "'" + s.replace("'", "'\\''") + "'"


# ---- the game profile: its own options, resolution presets, and the recommended rows for this device. From the AppImage's copy of the profile
# (usr/share/asterwake/profiles/<ID>.tsv, the build's dm/games/<ID>/game.tsv: what this host was built with) when it has one, else the pack's game.tsv
# (the profile of the build that prepared it)
def gtsv(pack):
    i = tsv(os.path.join(pack, 'pack.tsv')).get('title_id', '').upper() if pack else ''
    own = os.path.join(APPDIR, 'usr/share/asterwake/profiles', i + '.tsv')
    return own if i and os.path.isfile(own) else os.path.join(pack or '', 'game.tsv')

def profile_options(pack):
    """game.tsv option rows → [{key, label, help, when, value, needs, implies}]: a switch each; on = KEY=<value> (1 unless value=), off = no line"""
    out = []
    for r in tsv_rows(gtsv(pack), 'option') if pack else []:
        if len(r) < 3 or not re.fullmatch(r'[A-Z][A-Z0-9_]*', r[1]): continue
        o = {'key': r[1], 'label': r[2], 'help': r[3] if len(r) > 3 else '', 'when': 'restart', 'value': '1', 'needs': None, 'implies': None}
        for w in ' '.join(r[4:]).split():
            k, eq, v = w.partition('=')
            if not eq: o['when'] = w
            elif k in ('value', 'needs', 'implies'): o[k] = v
        out.append(o)
    return out

def res_presets(pack):
    """game.tsv res_preset rows → [(id, label)]"""
    return [(r[1], r[4] if len(r) > 4 else r[1]) for r in tsv_rows(gtsv(pack), 'res_preset') if len(r) >= 3] if pack else []

def device():
    """This system's GPU as a recommended row's match reads it: {gpu.vendor, gpu.device, driver.id, driver.version, name} (vulkaninfo --summary; the first GPU that is
    not a CPU renderer), or {} without vulkaninfo"""
    try: out = subprocess.run(['vulkaninfo', '--summary'], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, timeout=20).stdout
    except (OSError, subprocess.SubprocessError): return {}
    ids = {'DRIVER_ID_MESA_TURNIP': 18, 'DRIVER_ID_QUALCOMM_PROPRIETARY': 8, 'DRIVER_ID_MESA_RADV': 3, 'DRIVER_ID_MESA_LLVMPIPE': 13, 'DRIVER_ID_MESA_PANVK': 20}
    for blk in re.split(r'\nGPU\d+:\n', out)[1:]:
        f = dict(re.findall(r'^\s*(\w+)\s*=\s*(.+?)\s*$', blk, re.M))
        if f.get('deviceType', '').endswith('CPU'): continue
        d = {'name': f.get('deviceName', '?')}
        for k, src in (('gpu.vendor', 'vendorID'), ('gpu.device', 'deviceID')):
            try: d[k] = int(f.get(src, ''), 16)
            except ValueError: pass
        drv = f.get('driverID', '')
        d['driver.id'] = ids.get(drv.split()[0] if drv else '', None)
        m = re.search(r'\((0x[0-9a-fA-F]+)\)', f.get('driverVersion', ''))
        if m: d['driver.version'] = int(m.group(1), 16)
        return d
    return {}

COND = re.compile(r'([A-Za-z0-9_.]+)(?:&(0[xX][0-9a-fA-F]+|[0-9]+))?(!=|>=|<=|=|>|<)([0-9A-Za-z_.]+)')
def _num(s):
    try: return int(s, 0)
    except ValueError: return None

def row_matches(match, dev):
    if match == 'any': return True
    for cond in match.split(','):
        m = COND.fullmatch(cond)
        if not m: return False
        have = dev.get(m.group(1)); want = _num(m.group(4))
        if have is None or want is None: return False
        if m.group(2): have &= int(m.group(2), 0)
        op = m.group(3)
        if not {'=': have == want, '!=': have != want, '>=': have >= want, '<=': have <= want, '>': have > want, '<': have < want}[op]: return False
    return True

def recommended(pack, dev=None):
    """The game's recommended settings for this device as settings-file lines: key → value (None: no line). game.tsv recommend rows that match, in order (a later
    row's setting wins), as the Android launcher reads them (Recommend.java); the Android-only ones (driver, keep_gpu_up) are left out"""
    dev = device() if dev is None else dev; out = {}; opts = {o['key']: o for o in profile_options(pack)}
    for r in tsv_rows(gtsv(pack), 'recommend') if pack else []:
        if len(r) < 3 or not row_matches(r[1], dev): continue
        for kv in r[2:]:
            k, _, v = kv.partition('=')
            if k == 'res_preset': out['NX_SCENE'] = v
            elif k == 'fps_cap': out['NX_FPS_CAP'] = None if v == 'own' else v
            elif k == 'upscaler': out['DM_VK_PRESENT_SCALE'] = None if v == 'native' else v
            elif k == 'vegetation': out['DM_VK_VEGETATION'] = None if v == 'on' else '0'
            elif k == 'pso_async': out['DM_VK_PSO_ASYNC'] = '2' if v == 'on' else '0'
            elif k == 'predict_pipelines': out['DM_VK_PREDICT'] = '1' if v == 'on' else None
            elif k.startswith('option.') and k[7:] in opts: out[k[7:]] = opts[k[7:]]['value'] if v == 'on' else None
    return out

def first_settings(pack, dev=None):
    """A game with no settings file of its own gets one with the recommended settings for this device (the Odin 3's measured options: game.tsv
    recommend rows), once: before its first start or after its first Prepare. A file the player already has is never touched. The game's ID, or None"""
    i = tsv(os.path.join(pack, 'pack.tsv')).get('title_id', '').upper() if pack else ''
    path = os.path.join(CONF, i + '.env')
    if not i or os.path.exists(path): return None
    r = recommended(pack, dev)
    if not any(v is not None for v in r.values()): return None
    try: env_write(path, r, GAME_ENV_HEADER)
    except OSError: return None
    return i

def state(i, e, chain=None):
    """What a game needs next: ('run' | 'nohost' | 'nonup' | 'prepare' | 'again', text)"""
    chain = SRC.get('chain') if chain is None else chain
    if i not in hosts():
        if switch1(i): return 'nohost', 'A Switch 1 game: Asterwake runs Switch 2 games. For Switch 1, Peanuts Native is recommended'
        return 'nohost', 'This Asterwake cannot run this game yet'
    if not e.get('nup'): return 'nonup', 'Game file not found'
    if not e.get('pack'): return 'prepare', 'Needs preparing (once)'
    if chain and e.get('chain') and e['chain'] != chain and not kept_library(i, e, chain):
        # a library of another version with this host's ABI plays as it is (vka_shader.c lib_load: "playing version <V>, the same ABI"): Play stays, Prepare again is offered
        if same_abi(i, e): return 'run', 'Ready to play (Prepare again brings the newest shader fixes)'
        return 'again', 'Needs preparing again: Asterwake was updated'
    return 'run', 'Ready to play'

def data_dir(i): return os.path.join(os.environ.get('XDG_DATA_HOME', os.path.join(HOME, '.local/share')), 'asterwake', i)

# ---- one game's shaders, deleted from the launcher (the saves, settings and logs stay)
#   cache: what playing builds and builds again (the pipeline cache in <data>/temp, Mesa's cache in <data>/home/.cache, the library's internal copy in <data>/shlib)
#   pack:  the prepared pack with its shader library, and the Prepare work folders beside it (only Prepare makes them again: an hour or more)
def shader_paths(i, e):
    d = data_dir(i)
    cache = sorted(glob.glob(os.path.join(d, 'temp', 'vk_pipelines*'))) + [p for p in (os.path.join(d, 'home', '.cache', 'mesa_shader_cache'), os.path.join(d, 'shlib')) if os.path.lexists(p)]
    pack = []
    pk = (e or {}).get('pack')
    if pk and os.path.isfile(os.path.join(pk, 'pack.tsv')):
        pack = [p for p in (pk, pk + '-work', pk + '.new', pk + '.old') if os.path.lexists(p)]
    return cache, pack

def du(paths):
    n = 0
    for p in paths:
        if os.path.islink(p) or not os.path.isdir(p):
            try: n += os.lstat(p).st_size
            except OSError: pass
            continue
        for dp, _dn, fn in os.walk(p):
            for f in fn:
                try: n += os.lstat(os.path.join(dp, f)).st_size
                except OSError: pass
    return n

def human(n):
    for u in ('bytes', 'KB', 'MB', 'GB'):
        if n < 1024 or u == 'GB': return f'{n:.0f} {u}' if u in ('bytes', 'KB') else f'{n:.1f} {u}'
        n /= 1024

def game_running():
    return subprocess.run(['pgrep', '-f', '[u]sr/bin/nxhost_'], stdout=subprocess.DEVNULL).returncode == 0

def delete_paths(paths):
    """→ the paths that could not be deleted"""
    bad = []
    for p in paths:
        try:
            if os.path.isdir(p) and not os.path.islink(p): shutil.rmtree(p)
            else: os.remove(p)
        except FileNotFoundError: pass
        except OSError: bad.append(p)
    return bad

def leftover_ids():
    """Title IDs with a data folder that still holds shaders (their pack and game file gone): the launcher lists them so they can be cleaned"""
    root = os.path.dirname(data_dir('x'))
    return [os.path.basename(d) for d in glob.glob(os.path.join(root, '[0-9A-F]' * 16)) if shader_paths(os.path.basename(d), None)[0]]

def last_log(i):
    logs = sorted(glob.glob(os.path.join(data_dir(i), 'logs', '*.log')))
    return logs[-1] if logs else None

PACKSRC = os.path.join(APPDIR, 'usr/share/asterwake/pack-src.sh')   # (linux/tools/pack-src.sh: the pack tools, then the one profile a Prepare needs)

def tools_ready():
    src = os.path.join(PE, 'src-' + SRC['commit'][:12])
    return (os.access(os.path.join(src, 'linux/tools/linux-pack.sh'), os.X_OK) and os.access(os.path.join(PE, 'venv/bin/python'), os.X_OK)
            and os.access(os.path.join(PE, 'dotnet/dotnet'), os.X_OK))

def prepare_scripts(nup, out):
    """(the script that downloads the pack tools, or None when they are here; the script that prepares the game into <out>.new; the source folder).
    The tools come without the game profiles (the release's pack-tools asset, else GitHub's archive without the Switch 1 profiles); the pack step first
    makes sure the profile of this game is here (pack-src.sh profile: in the source, or downloaded into <packer>/profiles) and hands its folder to the packer"""
    src = os.path.join(PE, 'src-' + SRC['commit'][:12])
    tools = f'exec sh {shq(PACKSRC)} tools' if not tools_ready() else None
    i = nup_title_id(nup) or ''
    again = f'[ -d "{out}" ] && "{SELF}" --backup-saves prepare {i}; ' if i else ''   # (Prepare again: that game's saves first)
    pack = (again + f'd=$(sh {shq(PACKSRC)} profile {i}) || exit 1; DM_GAMES_DIR="${{d%/*}}" NX_PACK_ENV="{PE}" exec "{src}/linux/tools/linux-pack.sh" {shq(nup)} '
            f'-j 4 -J 6 --made-by "AppImage {SRC["commit"]}" --out "{out}.new"')
    return tools, pack, src

# ---- game profiles (the launcher's Game profiles page): the release's profiles.tsv for this version and the ones downloaded into <packer>/profiles
PROFILES = os.path.join(PE, 'profiles')
def profile_list():
    """[{id, name, switch, bytes, readiness, here}] from the release's profiles.tsv (pack-src.sh list; downloaded once per version), or None when this
    version's release has none (then Prepare downloads the whole source, Switch 2 profiles included)"""
    try: path = subprocess.run(['sh', PACKSRC, 'list'], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, timeout=60, env=step_env()).stdout.strip()
    except (OSError, subprocess.SubprocessError): return None
    if not path or not os.path.isfile(path): return None
    out = []
    for l in open(path, encoding='utf-8', errors='replace'):
        c = l.rstrip('\n').split('\t')
        if l.startswith('#') or len(c) < 7 or not re.fullmatch(r'[0-9A-F]{16}', c[0]): continue
        here = os.path.isfile(os.path.join(PROFILES, c[0], 'game.tsv')) or os.path.isfile(os.path.join(PE, 'src-' + SRC['commit'][:12], 'dm/games', c[0], 'game.tsv'))
        out.append({'id': c[0], 'name': c[1], 'switch': c[2], 'bytes': int(c[3]) if c[3].isdigit() else 0, 'readiness': c[4], 'here': here})
    return out

def profile_script(i, remove=False):
    """the script that downloads (or deletes) one game profile"""
    return f'exec sh {shq(PACKSRC)} {"remove" if remove else "profile"} {i}' + ('' if remove else ' >/dev/null')

def switch1(i): return (i or '').upper().startswith('0100')


# ---- launcher.log (AppRun's own log): what the window did, since a menu entry or Steam shows none of its output
def llog(msg):
    try:
        import time
        d = os.path.join(os.environ.get('XDG_DATA_HOME') or os.path.join(HOME, '.local/share'), 'asterwake'); os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, 'launcher.log'), 'a') as f: f.write(time.strftime('%Y-%m-%d %H:%M:%S ') + 'launcher: ' + msg + '\n')
    except OSError: pass
LLOG = '~/.local/share/asterwake/launcher.log'

def log_exception(t, v, tb):
    import traceback
    llog('exception: ' + ''.join(traceback.format_exception(t, v, tb)).rstrip().replace('\n', '\n    '))

# ---- the inhibitor a Prepare step runs under (no sleep while it runs). It is tried first with a command that cannot hang: a logind or polkit that asks
# for authorization or does not answer would hold the step before its first command (no download, an empty log). On failure the step runs without it
_inhibit = {}
def inhibitor(names=('systemd-inhibit',)):
    """(the command prefix, or [], and a note to log when an inhibitor exists but does not work)"""
    if names in _inhibit: return _inhibit[names]
    import tempfile
    cmd, notes = [], []
    for n in names:
        if not shutil.which(n): continue
        c = ['kde-inhibit', '--power', '--screenSaver'] if n == 'kde-inhibit' else ['systemd-inhibit', '--what=idle:sleep', '--why=Asterwake']
        with tempfile.TemporaryFile() as err:   # (a file, not a pipe: a child left holding a pipe would hold run() after the timeout)
            try:
                r = subprocess.run(c + ['true'], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=err, timeout=5, start_new_session=True)
                why = None if r.returncode == 0 else f'exit {r.returncode}'
            except subprocess.TimeoutExpired: why = 'no answer in 5 s'
            except OSError as e: why = str(e)
            if why: err.seek(0); why += (': ' + err.read().decode(errors='replace').strip()[:200]).rstrip(': ')
        if not why: cmd = c; break
        notes.append(f'{n} does not work here ({why})')
    note = ('; '.join(notes) + ': preparing without it (the device may sleep while it runs)') if notes and not cmd else ''
    if note: llog('inhibit: ' + note)
    _inhibit[names] = (cmd, note)
    return cmd, note

def step_env():
    """The environment of a Prepare step: every curl in it (the launcher's and linux-pack.sh's) gives up on a dead connection instead of waiting
    for ever, through a .curlrc of its own (CURL_HOME)"""
    d = os.path.join(PE, 'curl')
    try:
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, '.curlrc'), 'w') as f: f.write('connect-timeout = 30\nspeed-limit = 1024\nspeed-time = 90\n')
    except OSError: return None
    return dict(os.environ, CURL_HOME=d)

def tree_size(paths):
    """Bytes under these paths (files only, links not followed): a step that prints nothing still shows it is working by writing"""
    n = 0
    for root in paths:
        if os.path.isfile(root):
            try: n += os.lstat(root).st_size
            except OSError: pass
        for dp, dn, fn in os.walk(root):
            for f in fn:
                try: n += os.lstat(os.path.join(dp, f)).st_size
                except OSError: pass
    return n

QUIET_S = int(os.environ.get('NX_PREPARE_QUIET_S') or 60)
def quiet_text(secs, log):
    return (f'Preparing has shown no progress for {secs // 60} min {secs % 60} s: no output and nothing written. It may be stuck (no network, or the '
            f'system waiting for something).\n\nIts log: {tilde(log)}\n{LLOG}\n\nStop preparing, or keep waiting?')

# ---- updates: the newest release of the fork this AppImage comes from (the source file's "updates <owner/repo>" and "release <version>" lines; tags
# Asterwake-<version>, version armada-X.Y.Z). NX_UPDATE_CHECK=0 turns the check off
def _vtuple(v): return tuple(int(x) for x in re.findall(r'\d+', v or ''))

def check_update():
    """{'version', 'tag', 'url' (asset), 'size', 'sha256' or None, 'page'} when the repository has a newer release than this AppImage, else None
    (also on any error: no network is not worth a message)"""
    repo, mine = SRC.get('updates'), SRC.get('release')
    if not repo or not mine or os.environ.get('NX_UPDATE_CHECK') == '0': return None
    import json, urllib.request
    try:
        req = urllib.request.Request(f'https://api.github.com/repos/{repo}/releases/latest', headers={'Accept': 'application/vnd.github+json', 'User-Agent': 'Asterwake-launcher'})
        with urllib.request.urlopen(req, timeout=10) as r: rel = json.load(r)
    except Exception as e:
        llog(f'update check: {type(e).__name__}: {e}'); return None
    tag = rel.get('tag_name') or ''; ver = tag[len('Asterwake-'):] if tag.startswith('Asterwake-') else tag
    if ver.split('-')[0] != mine.split('-')[0] or _vtuple(ver) <= _vtuple(mine):
        llog(f'update check: newest {tag or "?"}, this AppImage {mine}'); return None
    a = next((a for a in rel.get('assets', []) if a.get('name', '').endswith('.AppImage')), None)
    if not a: return None
    d = a.get('digest') or ''
    llog(f'update check: {tag} is newer than {mine}')
    return {'version': ver, 'tag': tag, 'url': a.get('browser_download_url'), 'size': a.get('size'), 'sha256': d[7:] if d.startswith('sha256:') else None,
            'page': rel.get('html_url'), 'notes': (rel.get('body') or '').strip()}

def update_script(u):
    """The script that downloads the new AppImage beside this one and puts it in its place (checked: size, sha256 when GitHub gives it, ELF)"""
    new = SELF + '.new'
    chk = f'[ "$(sha256sum "{new}" | cut -d" " -f1)" = "{u["sha256"]}" ] || {{ echo "[RED] the download is not the release file (sha256)"; rm -f "{new}"; exit 1; }}; ' if u.get('sha256') else ''
    return (f'"{SELF}" --backup-saves update || true; set -e; rm -f "{new}"; echo "stage: Downloading {u["tag"]}…"; curl -fsSL --retry 3 --connect-timeout 30 --speed-limit 1024 --speed-time 90 '
            f'-o "{new}" {shq(u["url"])} || {{ rm -f "{new}"; echo "[RED] the download failed (no network?)"; exit 1; }}; '
            f'[ "$(stat -c %s "{new}")" = "{u["size"]}" ] || {{ echo "[RED] the download is incomplete"; rm -f "{new}"; exit 1; }}; ' + chk +
            f'[ "$(head -c 4 "{new}" | od -An -c | tr -d " ")" = "177ELF" ] || {{ echo "[RED] the download is not an AppImage"; rm -f "{new}"; exit 1; }}; '
            f'chmod +x "{new}"; mv -f "{new}" "{SELF}"; echo "updated: {u["tag"]}"')

def can_self_update(): return os.path.isfile(SELF) and SELF.endswith('.AppImage') and os.access(os.path.dirname(SELF) or '.', os.W_OK)
