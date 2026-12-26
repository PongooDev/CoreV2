#!/usr/bin/env python3
"""maplocs: does Core place every map location of a build right?

    python maplocs.py <build>                         check a build already read, and compare it with the build before it
    python maplocs.py <build> <pak folder> [--cl N]   read what isn't read yet from the build's paks first (not while a server runs)
    python maplocs.py --census <Core-Backend folder>  compare the places of all builds in Core-Backend with each other: places.md
    options:  --prev <build>      compare with this build instead of the nearest older one
              --log <server log>  compare the tool's places with what Core logged ("POI: ..." lines)
              --athena <file>     Core-Backend's gamedata/<CL>/athena.json (found by the CL when it is there)
              --engine <4.26>     the build's Unreal version, to read its paks
              --all               also list the locations of old seasons' quests
              --data <folder>     the data folder (else the CORE_MAPLOCS variable, else ./maplocs)

Everything goes to <data folder>/<build>/ : report.md (read this), locations.tsv, places.json. Keep it out of the repository:
it holds the build's own data.

<data folder>/settings.json names what this PC has: "pakread" (the pak reader, a CUE4Parse program that is not part of this
repository; docs/agents/new-build-bringup.md has its jobs and formats), "gamedata" (a list of Core-Backend gamedata folders)
and, for a copy of this file outside the repository, "core" (FortPoiVolume.cpp).

The placement is a port of Core's Season 13 path of FortPoiVolume.cpp (Resolve and RestorePoiVolumes, as a match has started),
so change both together; --log shows where they part. Not ported, since only builds before 12.50 need them: plot tags, arena
cameras, the terrain line traces (Mount F8), Bob's containers (the dump has no texture data).

Verdicts: right   = the build's own data gives the place and no check speaks against it, or a rule found it and a second,
                    independent source (its region of the discovery mask, or its number in the level's name) agrees
          guessed = a rule by names found it and nothing confirms it, or a check speaks against the place
          missing = nothing places it, though the build uses it
"""
import argparse, collections, csv, functools, glob, json, math, os, re, struct, subprocess, sys, time

# The data folder: --data, the CORE_MAPLOCS variable, or "maplocs" in the current folder.
ROOT = next((sys.argv[i + 1] for i, a in enumerate(sys.argv[:-1]) if a == '--data'), os.environ.get('CORE_MAPLOCS', 'maplocs')).replace('\\', '/').rstrip('/')
SETTINGS = json.load(open(ROOT + '/settings.json', encoding='utf-8')) if os.path.exists(ROOT + '/settings.json') else {}
CORE = SETTINGS.get('core') or os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'FortniteGame/Source/FortniteGame/Private/Athena/FortPoiVolume.cpp')
MAPDIR = 'FortniteGame/Content/Athena/Apollo/Maps/'
MAPNAME = 'Apollo_Terrain'


def set_map(path):
    global MAPDIR, MAPNAME
    if path: MAPDIR, MAPNAME = path[:path.rindex('/') + 1], os.path.splitext(os.path.basename(path))[0]


def find_map(files):
    """The Battle Royale island: the largest ..._Terrain.umap of the build (Athena_Terrain to 10.40, Apollo_Terrain from 11.00)."""
    all_ = [f for f in files if re.search(r'/Athena/(?:.*/)?Maps/[A-Za-z]+_Terrain\.umap$', f)]
    return max(all_, key=lambda f: int(files[f]), default=None)


# ---------------------------------------------------------------- reading a build's paks
def server_runs():
    if os.name != 'nt': return False
    import ctypes, ctypes.wintypes as w
    # A process snapshot: tasklist goes through WMI, which can take minutes on a PC at full load.
    class Entry(ctypes.Structure):
        _fields_ = [('size', w.DWORD), ('usage', w.DWORD), ('pid', w.DWORD), ('heap', ctypes.c_size_t), ('module', w.DWORD), ('threads', w.DWORD), ('parent', w.DWORD), ('priority', w.LONG), ('flags', w.DWORD), ('exe', w.WCHAR * 260)]
    k = ctypes.WinDLL('kernel32'); k.CreateToolhelp32Snapshot.restype = w.HANDLE
    k.Process32FirstW.argtypes = k.Process32NextW.argtypes = [w.HANDLE, ctypes.POINTER(Entry)]; k.CloseHandle.argtypes = [w.HANDLE]
    h, e, found = k.CreateToolhelp32Snapshot(2, 0), Entry(), False
    e.size = ctypes.sizeof(Entry)
    ok = k.Process32FirstW(h, ctypes.byref(e))
    while ok:
        found = found or e.exe.lower().startswith('fortniteclient-win64')
        ok = k.Process32NextW(h, ctypes.byref(e))
    k.CloseHandle(h)
    return found


class Reader:
    """The pak reader: one process that opens the paks once (minutes on a busy PC) and then does all jobs. When the build's
    file list is known it opens only the paks that hold what is asked for."""
    def __init__(s, folder, paks, engine):
        s.exe, s.paks, s.engine, s.logpath = SETTINGS.get('pakread', ''), paks, engine, folder + '/extract.log'
        s.index, s.index_path, s.p, s.open, s.expected = {}, folder + '/files.txt', None, None, set()
        if os.path.exists(s.index_path): s.read_index()

    def read_index(s):
        for l in open(s.index_path, encoding='utf-8'):
            f = l.rstrip('\n').split('\t')
            if len(f) == 3: s.index[f[0]] = f[1:]

    def files(s):
        """{path: size} of every file of the build. Opens no package."""
        if not s.index:
            s.job([], 'list', s.index_path)
            s.read_index()
        return {f: int(x[0]) for f, x in s.index.items()}

    def paks_of(s, wanted):
        """The paks that hold these files and the parts beside them (.uexp, .ubulk)."""
        stems = {os.path.splitext(f.replace('raw:', ''))[0].lower() for f in wanted}
        return {x[1] for f, x in s.index.items() if os.path.splitext(f)[0].lower() in stems and x[1]}

    def start(s, need):
        s.stop()
        s.open = need
        s.log = open(s.logpath, 'a', encoding='utf-8')
        # The exe reads the keys from FModel's settings and never prints them.
        s.p = subprocess.Popen([s.exe, s.paks, s.engine] + sorted(need or ()), stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=s.log, text=True, encoding='utf-8')
        s.answer('opening ' + ('%d paks' % len(need) if need else 'every pak'), ('ready',))

    def answer(s, what, good=('ok',)):
        start = time.time()
        for l in s.p.stdout:
            s.log.write(l); s.log.flush()
            if l.startswith(good): print('  %s: %s, %d s' % (what, l.strip(), time.time() - start), flush=True); return
            if l.startswith('error'): break
        else: l = 'it ended'
        sys.exit('the pak reader failed at %s: %s; see %s' % (what, l.strip(), s.logpath))

    def job(s, wanted, *parts):
        need = s.paks_of(wanted) if wanted and s.index else None
        # A reader with every pak open does any job; one with a few is started again only if a pak is missing.
        if not s.p or s.open is not None and (need is None or need - s.open): s.start(need if need is None else need | s.expected)
        s.p.stdin.write('\t'.join(parts) + '\n'); s.p.stdin.flush()
        s.answer(parts[0] + (' of %d files' % len(wanted) if wanted else ''))

    def stop(s):
        if s.p: s.p.stdin.close(); s.p.wait(); s.log.close()
        s.p = None

    def listed(s, wanted):
        path = s.logpath[:-len('extract.log')] + 'wanted.txt'
        open(path, 'w', encoding='utf-8', newline='\n').write('\n'.join(wanted) + '\n')
        return path

    def json(s, out, wanted):
        """Reads the files that aren't in `out` yet. The reader names a file only when it is whole, so a stopped read goes on."""
        os.makedirs(out, exist_ok=True)
        def there(f): return os.path.exists(out + '/' + (os.path.basename(f) if f.startswith('raw:') else os.path.splitext(os.path.basename(f))[0] + '.json'))
        todo = [f for f in dict.fromkeys(wanted) if f.replace('raw:', '') in s.index and not there(f)]
        if todo: s.job(todo, 'json', out, s.listed(todo))


def extract(folder, paks, prev, engine):
    """Reads what isn't there yet, the most useful first, so a read that was stopped goes on where it was."""
    if server_runs():
        sys.exit('a game server is running: reading paks would slow it down. Try again when it is done.')
    if not os.path.exists(SETTINGS.get('pakread', '')):
        sys.exit('settings.json in %s names no pakread: the pak reader is needed to read a build (see the top of this file)' % ROOT)
    # The reader looks the folder up in FModel's settings as it is written there.
    paks = os.path.normpath(os.path.abspath(paks))
    j, reader = folder + '/json', Reader(folder, paks, engine)
    os.makedirs(j, exist_ok=True)
    print('reading the paks into', folder, flush=True)
    files = reader.files()
    island = find_map(files)
    if not island: sys.exit('no ..._Terrain.umap in the build: give this tool the name of its island (find_map)')
    set_map(island)
    info = json.load(open(folder + '/build.json')) if os.path.exists(folder + '/build.json') else {}
    if info.get('map') != island: info['map'] = island; json.dump(info, open(folder + '/build.json', 'w'))
    maps = {f: size for f, size in files.items() if '/Maps/' in f and f.lower().endswith('.umap')}
    # The levels that hold volumes: by name those that did in the build before, then only new and changed levels are opened to look.
    before = {os.path.splitext(os.path.basename(f))[0].lower() for f in glob.glob('%s/%s/json/*.json' % (ROOT, prev))} if prev else set()
    known = [f for f in maps if os.path.splitext(os.path.basename(f))[0].lower() in before]
    mask = MAPDIR + 'UI/' + MAPNAME + '_Minimap_Discoverabilty'
    q = 'FortniteGame/Content/Quests/'
    ai = 'FortniteGame/Content/Athena/AI/Phoebe/ManagerData/'
    tables = [q + 'QuestIndicatorData.uasset', q + 'QuestTagToLocationDataRows.uasset', ai + 'Phoebe_ManagerData.uasset', MAPDIR + MAPNAME.split('_')[0] + '_POI_Foundations.umap',
              'raw:' + mask + '.uasset', 'raw:' + mask + '.uexp']
    # This season's quests: their objectives hold the location tags they count with.
    season = os.path.basename(folder).split('.')[0]
    # From 15.00 they are in the season's own game feature.
    want = re.compile(r'(/quests/.*(season%s/|_s%s_)|/battlepasss%s/content/items/questitems/).*\.uasset$' % (season, season, season), re.I)
    quests = [f for f in files if want.search(f)]
    # Places that are plain mesh actors (mesh_actors), which only their levels' own JSON tells apart: the Sentinels, 14.10's panther
    # statue and the land of Stark Industries.
    tables += [f for f in files if re.search(r'(_Hightower_Robot|_Landmark_PantherMonument|_POI_Sphere_Disk)_\w+\.umap$|/(S_Hightower_(Head|Body)|Hightower_CableSet|S_Hightower_Landmark_PantherStatue|SM_Apollo_SL_Test)_\w+\.uasset$', f)]
    old = Reader('%s/%s' % (ROOT, prev), '', '').files() if prev and os.path.exists('%s/%s/files.txt' % (ROOT, prev)) else {}
    look = sorted(f for f in maps if f not in known and old.get(f) != maps[f])
    # The levels the map streams can be in any folder.
    world = [] if os.path.exists(folder + '/world.tsv') else [f for f in files if f.lower().endswith('.umap')]
    reader.expected = reader.paks_of(tables + known + quests + look + world)
    reader.json(j, tables + known)
    if not os.path.exists(j + '/QuestIndicatorData.json'):
        print('  note: no QuestIndicatorData at', q)
    reader.json(j + '/quests', quests)
    if world: reader.job(world, 'world', island, folder + '/world.tsv')
    print('  %d levels hold volumes by name, %d of %d are new or changed' % (len(known), len(look), len(maps)), flush=True)
    os.makedirs(folder + '/scan', exist_ok=True)
    found = []
    for i in range(0, len(look), 200):
        out, part = '%s/scan/%04d.txt' % (folder, i), look[i:i + 200]
        if not os.path.exists(out): reader.job(part, 'scan', reader.listed(part), out)
        found += [l.strip() for l in open(out, encoding='utf-8') if l.strip().endswith('.umap') and not l.startswith('fail')]
    reader.json(j, found)
    reader.stop()


# ---------------------------------------------------------------- small geometry
def rot(x, y, yaw):
    c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    return x * c - y * s, x * s + y * c


class Box:
    def __init__(s, lo=None, hi=None): s.lo, s.hi = (list(lo), list(hi)) if lo else (None, None)
    def add(s, p):
        s.lo = [min(a, b) for a, b in zip(s.lo, p)] if s.lo else list(p)
        s.hi = [max(a, b) for a, b in zip(s.hi, p)] if s.hi else list(p)
    def join(s, b):
        if b.lo: s.add(b.lo); s.add(b.hi)
    def mid(s): return [(a + b) / 2 for a, b in zip(s.lo, s.hi)]
    def ext(s): return [(b - a) / 2 for a, b in zip(s.lo, s.hi)]
    def xy(s, x, y): return s.lo[0] <= x <= s.hi[0] and s.lo[1] <= y <= s.hi[1]
    def has(s, p): return all(a < v < b for a, v, b in zip(s.lo, p, s.hi))
    def diag2(s): return sum((b - a) ** 2 for a, b in zip(s.lo, s.hi))


@functools.lru_cache(None)
def words(name):
    out, w = [], ''
    for c in name:
        if not c.isalnum():
            if w: out.append(w.lower())
            w = ''
            continue
        if w and ((w[-1].islower() and c.isupper()) or w[-1].isdigit() != c.isdigit()):
            out.append(w.lower()); w = ''
        w += c
    if w: out.append(w.lower())
    return out


def name_words(n): return [w for w in words(n) if w != 'the']
def says_enough(w): return len(w) > 1 or (len(w) == 1 and len(w[0]) >= 4 and not w[0].isdigit())
def sequence(h, n): return bool(n) and any(h[i:i + len(n)] == n for i in range(len(h) - len(n) + 1))
def names(h, n): return bool(n) and any(all(h[i + k].startswith(n[k]) for k in range(len(n))) for i in range(len(h) - len(n) + 1))


def place_key(tag):
    s = tag.split('.')
    return ''.join(s[3:]).lower() if len(s) >= 4 and s[:2] == ['Athena', 'Location'] else ''


# ---------------------------------------------------------------- a build's data
class Place:
    def __init__(s, name, box, org, foundation=False, yaw=0.0, level=''):
        s.name, s.box, s.org, s.foundation, s.yaw, s.level = name, box, org, foundation, yaw, level


class Actor:
    __slots__ = ('depth', 'level', 'name', 'cls', 'p', 'yaw', 'tags', 'extra', 'pkg')


class Build:
    def __init__(s, name, folder):
        s.name, s.folder = name, folder
        s.info = json.load(open(folder + '/build.json')) if os.path.exists(folder + '/build.json') else {}
        s.season = int(name.split('.')[0])
        s.notes = []
        s.read_world(); s.read_mask(); s.read_quest_data(); s.read_volumes(); s.read_phoebe()

    def js(s, n):
        f = s.folder + '/json/' + n + '.json'
        return json.load(open(f, encoding='utf-8')) if os.path.exists(f) else None

    def level_files(s):
        f = s.folder + '/files.txt'
        if not os.path.exists(f): return set()
        with open(f, encoding='utf-8', errors='replace') as h: return {x.split('\t')[0].rsplit('/', 1)[-1][:-5].lower() for x in h if '.umap\t' in x}

    def read_world(s):
        s.actors, s.plots, seen = [], [], set()
        with open(s.folder + '/world.tsv', encoding='utf-8') as f:
            next(f)
            for g in csv.reader(f, delimiter='\t', quoting=csv.QUOTE_NONE):
                a = Actor()
                a.depth, a.level, a.name, a.cls = int(g[0]), g[1], g[2], g[3]
                a.p, a.yaw = (float(g[4]), float(g[5]), float(g[6])), float(g[7])
                a.tags = [t for t in re.split(r'[|,;]', g[11]) if t and t[0] != '#']
                a.extra = g[12]
                if a.cls == '@VOLUME':
                    s.actors.append(a); continue
                # A level two foundations stream at one place (flooded and dry Slurpy Swamp) counts once.
                k = (a.cls, round(a.p[0] / 8), round(a.p[1] / 8), round(a.p[2] / 8), a.extra if 'worlds=' in a.extra else '')
                if k in seen: continue
                seen.add(k); s.actors.append(a)
                if 'worlds=' in a.extra:
                    ex = dict(x.split('=', 1) for x in a.extra.split(';') if '=' in x)
                    b = [float(v) for v in ex['sbb'].split(',')] if 'sbb' in ex else [0] * 6
                    box = Box()
                    for x in (b[0], b[3]):
                        for y in (b[1], b[4]):
                            for z in (b[2], b[5]):
                                q = rot(x, y, a.yaw); box.add((a.p[0] + q[0], a.p[1] + q[1], a.p[2] + z))
                    for w in dict.fromkeys(ex['worlds'].split('|')):
                        n = w.split('/')[-1].split('.')[0]
                        if n: s.plots.append(Place(n, box, a.p, True, a.yaw)); s.plots[-1].actor = (a.level, a.name)
        s.real = [a for a in s.actors if a.cls != '@VOLUME']
        # Foundations a Blueprint of the map puts in place when the match runs (Apollo_WaterSetup_Foundations: the barges drift).
        d = s.js(MAPNAME.split('_')[0] + '_POI_Foundations')
        s.dynamic = {e['Name'] for e in d or [] if 'StartDisabled' in str(e.get('Properties', {}).get('DynamicFoundationType'))}
        if not d: s.notes.append('no POI foundations level read: which plots move at run time is not known')
        # Which calendar event turns such a plot on (BP_CalendarDynamicPOISelect's New), without the ones the map's own Blueprints do.
        s.switched = collections.defaultdict(list)
        for e in d or []:
            if 'CalendarDynamicPOISelect' not in e.get('Type', ''): continue
            for x in e.get('Properties', {}).get('New') or []:
                s.switched[str((x.get('Value') or {}).get('ObjectName', '')).rstrip("'").rsplit('.', 1)[-1]].append(x['Key'])
        for p in s.plots: p.words = words(re.sub(r'_\d+$', '', p.name)); p.tile = p.name.startswith((MAPNAME + '_Sub_', 'Sublevel_X'))
        s.classes = collections.defaultdict(list)
        for a in s.real: s.classes[a.cls].append(a)
        s.cwords = {c: words(c) for c in s.classes}
        s.terrain = [a for a in s.real if a.level.startswith(MAPNAME + '_Sub_')]
        s.bylevel = collections.defaultdict(list)
        for a in s.real: s.bylevel[a.level.lower()].append(a)
        s.tagged = collections.defaultdict(list)
        for a in s.real:
            for t in a.tags: s.tagged[t].append(a)
        loot = re.compile(r'^(Tiered_|Athena_Ammo|.*Chest.*|.*AmmoBox.*|B_Athena_VendingMachine)', re.I)
        s.loot = [a for a in s.real if loot.match(a.cls) and 'Parent' not in a.cls]
        s.lootby = collections.defaultdict(list)
        for a in s.loot: s.lootby[a.level].append(a)

    def read_mask(s):
        s.regions = collections.defaultdict(list)
        s.mask, s.W, s.N = None, float(s.info.get('mapwidth', 259840)), 0
        base = s.folder + '/json/' + MAPNAME + '_Minimap_Discoverabilty'
        # From 14.40 the package is one chunk of an IoStore container: no .uexp, and its bulk data's offset still counts the
        # header the container left out.
        single = os.path.exists(base + '.uasset') and not os.path.exists(base + '.uexp')
        if not single and not os.path.exists(base + '.uexp'):
            s.notes.append('no discovery mask'); return
        head, d = os.path.getsize(base + '.uasset'), open(base + ('.uasset' if single else '.uexp'), 'rb').read()
        for n in (4096, 2048, 1024, 512):
            c, at = n * n, -1
            pair = struct.pack('<ii', c, c)
            while (at := d.find(pair, at + 1)) >= 0:
                if at >= 4 and at + 16 + c <= len(d) and (struct.unpack_from('<q', d, at + 8)[0] > 0 if single else struct.unpack_from('<q', d, at + 8)[0] == head + at + 16):
                    s.mask, s.N = d[at + 16:at + 16 + c], n
                    break
            if s.mask: break
        if not s.mask: s.notes.append('the discovery mask has no inline pixels')
        for i, v in enumerate(s.mask or b''):
            if v: s.regions[v].append(i)

    def world_of(s, i): return (0.5 - (i // s.N + .5) / s.N) * s.W, ((i % s.N + .5) / s.N - .5) * s.W

    def in_region(s, x, y, bit):
        if not s.mask or bit <= 0: return False
        px, py = math.floor((y / s.W + .5) * s.N), math.floor((.5 - x / s.W) * s.N)
        return 0 <= px < s.N and 0 <= py < s.N and s.mask[py * s.N + px] == bit

    def read_quest_data(s):
        s.quest, s.rows = [], {}
        d = s.js('QuestIndicatorData')
        for e in (d[0]['Properties'].get('ChallengeMapPoiData') or []) if d else []:
            w = e['WorldLocation']
            ev = e.get('CalendarEventsRequired')
            s.quest.append(dict(tag=e['LocationTag']['TagName'], p=(w['X'], w['Y'], w['Z']), text=(e.get('Text') or {}).get('SourceString', ''), events=ev or [],
                                entry=True, pivot=ev is not None))
        t = s.js('QuestTagToLocationDataRows')
        for k, r in (t[0]['Rows'].items() if t else []):
            w = r['WorldLocation']; s.rows[k] = (w['X'], w['Y'], w['Z'])
            s.quest.append(dict(tag=k, p=s.rows[k], text='', events=[], entry=False, pivot=not k.startswith('Athena.Location.POI.')))
        if not s.quest: s.notes.append('no quest indicator data: Core gives this build the Season 11 sources, which this tool does not port')

    def read_volumes(s):
        s.volumes = []
        at = {(a.level, a.name): a for a in s.actors if a.cls == '@VOLUME'}
        for f in sorted(glob.glob(s.folder + '/json/*.json')):
            lv = os.path.basename(f)[:-5]
            if lv.endswith('.verts') or 'LocationVolumes' not in lv and (lv not in {k[0] for k in at}): continue
            d = json.load(open(f, encoding='utf-8'))
            M, C = {}, {}
            for e in d:
                o = e.get('Outer'); o = o.get('ObjectName', '') if isinstance(o, dict) else ''
                o = o.split('.')[-1].rstrip("'")
                if e['Type'] == 'Model': M[o] = e
                elif e['Type'] == 'FortPoi_DiscoverableComponent': C[o] = e.get('Properties', {})
            for e in d:
                if e['Type'] != 'FortPoiVolume': continue
                p, n = e.get('Properties', {}), e['Name']
                b = M[n]['Bounds'] if n in M else None
                c = C.get(n, {})
                v = dict(name=n, level=lv, tags=p.get('LocationTags') or [], events=p.get('EventsEnabledDuring') or [], size=p.get('CurrentFortPoiVolumeSize', 0) or 0,
                         large=p.get('LargeGameVolume', 9000), bit=c.get('DiscoverMinimapBitId', 0), facing=(c.get('PlayerFacingName') or {}).get('SourceString', ''),
                         quest=re.split(r'[./]', (c.get('QuestPartOf') or {}).get('AssetPathName') or '')[-1].lower(), objective=(c.get('QuestObjectiveBackendName') or '').lower(),
                         org=[b['Origin'][k] for k in 'XYZ'] if b else [0] * 3, ext=[b['BoxExtent'][k] for k in 'XYZ'] if b else [0] * 3,
                         own='LocationVolumes' not in lv, streamed=(lv, n) in at)
                # One for each copy of its level on the map (the dry and the flooded farm's barn).
                for p in [p for p in s.plots if v['own'] and p.name.lower() == lv.lower()] or [None]: s.volumes.append(dict(v, plot=p))
        s.voltags = {t for v in s.volumes for t in v['tags']}
        s.volumes.sort(key=lambda v: 2 if any(t.startswith('Athena.Quests.') for t in v['tags']) else 1 if any(t.startswith('Athena.Location.Biome.') for t in v['tags']) else 0)

    def read_phoebe(s):
        d = s.js('Phoebe_ManagerData')
        s.phoebe = {k[11:-10]: v['Keys'][0]['Value'] for k, v in d[0]['Rows'].items() if k.startswith('Phoebe.POI.') and k.endswith('.IsEnabled')} if d else {}
        if not d: s.notes.append('no Phoebe_ManagerData')


# ---------------------------------------------------------------- Core's placement
def read_transforms():
    """Season12Transforms out of Core's own source, so the two can't differ."""
    if not os.path.exists(CORE):
        sys.exit('no FortPoiVolume.cpp: run the copy in CoreV2/tools, or name the file as "core" in settings.json')
    text = open(CORE, encoding='utf-8', errors='replace').read()
    m = re.search(r'Season12Transforms\[\]\s*=\s*\{(.*?)\n\};', text, re.S)
    num = r'(-?[\d.]+)f?'
    vec = r'FVector\(%s, %s, %s\)' % (num, num, num)
    out = []
    for r in re.finditer(r'\{ L"([^"]+)", %s, %s, (true|false), %s, %s, %s(?:, L"([^"]+)")? \}' % (vec, num, vec, num, vec), m.group(1) if m else ''):
        g = r.groups()
        f = [float(x) for x in g[1:5]]
        out.append(dict(tag=g[0], ext=f[:3], size=f[3], loc=g[5] == 'true', at=tuple(map(float, g[6:9])), yaw=float(g[9]), scale=[float(x) for x in g[10:13]], name=g[13]))
    return out


TRANSFORMS = read_transforms()


# HasGrownSinceSeason12
def grown(v, t): return t['loc'] and t['size'] > 0 and v['size'] > t['size'] * 1.0001 and any(x.startswith('Athena.Quests.') for x in v['tags'])


def transform_of(v):
    for t in TRANSFORMS:
        if all(abs(a - b) < 1 for a, b in zip(t['ext'], v['ext'])) and (v['size'] > 0 if not t['size'] else abs(v['size'] - t['size']) <= t['size'] * 1e-4 or grown(v, t)) \
                and (not t['name'] or t['name'] == v['name']) and t['tag'] in v['tags']:
            return t


def scale_of(v):
    sq = [e * e for e in v['ext']]; size = v['size']
    if size <= 0 or sum(sq) <= 0: return [1, 1, 1]
    t = transform_of(v)
    if t:
        if t['size'] and not grown(v, t): return t['scale']
        k = math.sqrt(size / 4 / sum((e * c) ** 2 for e, c in zip(v['ext'], t['scale'])))
        return [c * k for c in t['scale']]
    def is_round(x): return .25 < x < 4 and min(abs(x * n - round(x * n)) / n for n in (32, 20)) < 2e-5
    mean = math.sqrt(size / 4 / sum(sq))
    if abs(mean - 1) > 2e-5 and not is_round(mean):
        for axes in (3, 1, 2, 4):
            ch = sum(q for i, q in enumerate(sq) if axes >> i & 1); kept = sum(sq) - ch
            k = (size / 4 - kept) / ch if ch > 0 else 0
            if k > 0 and is_round(math.sqrt(k)): return [math.sqrt(k) if axes >> i & 1 else 1 for i in range(3)]
    return [mean] * 3


def subject_of(v):
    for tag in v['tags']:
        s, num, numbered = tag.split('.'), 0, False
        if s[-1].isdigit(): num, numbered = int(s.pop()), True
        elif len(s) > 1 and len(s[-1]) == 1 and s[-1].isalpha(): num, numbered = ord(s.pop().upper()) - 64, True
        if s and s[-1]: return s[-1], num, tag.rsplit('.', 1)[0] if numbered else ''
    return (v['name'].rsplit('_', 1)[-1], 0, '') if not v['tags'] else ('', 0, '')


def groups_of(places, margin):
    g = list(range(len(places)))
    near = lambda a, b: a.lo[0] - margin <= b.hi[0] and b.lo[0] - margin <= a.hi[0] and a.lo[1] - margin <= b.hi[1] and b.lo[1] - margin <= a.hi[1]
    def find(i):
        while g[i] != i: g[i] = g[g[i]]; i = g[i]
        return i
    for i in range(len(places)):
        for j in range(i + 1, len(places)):
            a, b = find(i), find(j)
            if a != b and near(places[i].box, places[j].box): g[max(a, b)] = min(a, b)
    out = collections.OrderedDict()
    for i, p in enumerate(places): out.setdefault(find(i), []).append(p)
    return list(out.values())


def centre(ps):
    b = Box()
    for p in ps: b.join(p.box)
    return b.mid()


def innermost(ps):
    area = lambda b: (b.hi[0] - b.lo[0]) * (b.hi[1] - b.lo[1])
    inside = lambda b, m: b.lo[0] < m[0] < b.hi[0] and b.lo[1] < m[1] < b.hi[1]
    return [p for p in ps if not any(o is not p and area(o.box) < area(p.box) and inside(p.box, o.box.mid()) for o in ps)]


def number_of(name_words, thing):
    """NumberOfThing: the first number of two digits or more after the thing's words."""
    for i in range(len(name_words)):
        j, k = '', i
        while k < len(name_words) and len(j) < len(thing): j += name_words[k]; k += 1
        if j == thing:
            n = next((int(w) for w in name_words[k:] if len(w) > 1 and w.isdigit()), None)
            if n is not None: return n
    return -1


def median(v): return sorted(v)[len(v) // 2] if v else 0.0
def point(n, p, **k): return Place(n, Box(p, p), p, **k)
def actor_place(a): return point(a.cls, a.p, yaw=a.yaw, level=a.level)
def at(p): return '(%.0f, %.0f, %.0f)' % tuple(p)


# The dump has no class tree: the names of actors that aren't ABuildingActors.
NOT_BUILDING = r'Landscape|WorldSettings|Volume|Camera|Light|Audio|Decal|Emitter|StaticMeshActor|Foundation|LF_|Spawner|Blocking|PlayerStart|Bounds|Reflection|Fog|Niagara|BP_'


class R:
    """FResolved."""
    def __init__(s, kind='', src='', places=(), landmark=False, pivot=False, exact=False, inplace=False, yaw=0.0, thing=None, reason='', unscaled=False):
        s.kind, s.src, s.places, s.landmark, s.pivot, s.exact, s.inplace, s.yaw, s.thing, s.reason, s.unscaled = kind, src, list(places), landmark, pivot, exact, inplace, yaw, thing, reason, unscaled


class Placer:
    def __init__(s, b):
        s.b, s.placed, s.pivots = b, collections.defaultdict(list), {}
        s.vols = b.volumes
        s.fam, s.same, s.namedby = {}, collections.defaultdict(list), [set() for _ in b.plots]
        for v in s.vols:
            v['subj'] = subject_of(v); v['scale'] = scale_of(v)
            v['oe'] = [e * k for e, k in zip(v['ext'], v['scale'])]; v['oo'] = [e * k for e, k in zip(v['org'], v['scale'])]
            if v['tags']: s.same[v['tags'][0]].append(v)
            n, num, fam = v['subj']
            if fam:
                f = s.fam.setdefault(fam, dict(nums=[], margin=0, ends=set(), known=[]))
                end = s.end_of(v)
                if end: f['ends'].add(end[0])
                elif s.known_middle(v): f['known'].append(s.known_middle(v))
                else: f['nums'].append(num)
                f['margin'] = max(f['margin'], v['oe'][0], v['oe'][1])
            w = name_words(n)
            if len(w) > 1:
                for i, p in enumerate(b.plots):
                    if names(p.words, w): s.namedby[i].add(n.lower())
        for f in s.fam.values(): f['nums'].sort()
        for x in s.same.values(): x.sort(key=lambda v: v['name'])

    # Quest data so far from 12.61's own volume that the boxes don't touch (IsQuestLocationAstray).
    def astray(s, v, q, t):
        if t and t['loc'] and not q.pivot and not grown(v, t): return True  # IsOnlyMarked
        return bool(t and t['loc']) and max(abs(q.places[0].box.lo[i] - t['at'][i]) for i in (0, 1)) > max(v['oe'][:2]) * 2

    # Where the build's quest data or 12.61 has it (FFamily::Known).
    def known_middle(s, v):
        t, q = transform_of(v), s.quest_location(v)
        if q and s.astray(v, q, t): q = None
        if not q and not (t and t['loc']): return
        at, piv = (q.places[0].box.lo, q.pivot) if q else (t['at'], True)
        d = rot(v['oo'][0], v['oo'][1], t['yaw'] if t else 0.0) if piv else (0, 0)
        return at[0] + d[0], at[1] + d[1]

    def end_of(s, v):
        for t in v['tags']:
            g = t.split('.')
            if len(g) == 5 and g[:2] == ['Athena', 'Quests'] and g[4] in ('Top', 'Bottom'): return g[3].lower(), g[4] == 'Top'

    # The sources, most exact first (Resolve).
    def resolve(s, v):
        n, num, fam = v['subj']
        if not n: return R(reason='its location tags name nothing')
        sw = words(n)
        if len(sw) > 1 and sw[0] == 'the': sw = sw[1:]
        t = transform_of(v)
        q = s.quest_location(v)
        if q and not s.astray(v, q, t): return q
        known = R("12.61's own transforms", 'where 12.61 has it', [point('12.61', t['at'])], landmark=True, pivot=True) if t and t['loc'] else None
        if known and not grown(v, t): return known
        r = s.own_level(v, sw)
        if r: return r
        if known:
            known.kind, known.src = "12.61's volume, larger since", known.src + ', larger since'
            return known
        for f in (s.end_place, s.same_tag, s.sentinel_head, s.quest_mesh, s.quest_room):
            r = f(v, sw)
            if r: return r
        r = s.landmark(v, n)
        if r: return r
        mappoi = any(re.match(r'Athena\.Location\.(POI|UnnamedPOI)\.', t, re.I) for t in v['tags'])
        if not mappoi:
            ps = [actor_place(a) for a in s.b.real if any(t.rsplit('.', 1)[-1].lower() == n.lower() for t in a.tags)]
            if ps: return R('gameplay tags', 'actors tagged *.' + n, ps)
        r = s.numbered(v, n, num, fam)
        if r: return r
        r = s.by_name(v, n, num, fam, sw)
        if not r.places and not fam:
            k = s.kind_in_place(v)
            if k: return k
        return r

    def quest_location(s, v):
        Q, ev = s.b.quest, v['events']
        share = lambda q: any(e in ev for e in q['events'])
        pick = lambda f: next((q for q in Q if f(q)), None)
        hit = how = None
        for step in range(3):
            for t in v['tags']:
                hit = pick([lambda q: q['entry'] and q['tag'].lower() == t.lower() and sorted(q['events']) == sorted(ev),
                            lambda q: not q['entry'] and q['tag'].lower() == t.lower(),
                            lambda q: q['entry'] and q['tag'].lower() == t.lower() and (share(q) or not q['events'] or not ev)][step])
                if hit: how = ["the challenge map's entry for its tag", "its tag's row of the quest location table", "the challenge map's entry for its tag"][step]; break
            if hit: break
        for t in v['tags'] if not hit else ():
            g = t.split('.')
            if len(g) == 5 and g[:2] == ['Athena', 'Location'] and g[2].lower() == 'unnamedpoi' and not hit:
                want = 'athena.location.quest.%s.%s' % (g[3].lower(), v['name'].rsplit('_', 1)[-1].lower())
                numbered = 'athena.location.unnamedlpoi.%s%s' % (g[3].lower(), g[4].lower())
                hit = pick(lambda q: not q['entry'] and q['tag'].lower() in (want, numbered))
                how = "the quest location table's row of the quest place it is the landmark of"
        if not hit and v['facing']:
            nm = lambda q: q['entry'] and q['text'].lower() == v['facing'].lower()
            hit = pick(lambda q: nm(q) and share(q)) or pick(lambda q: nm(q) and not q['events']) or pick(nm)
            how = "the challenge map's entry for its map name"
        if hit:
            return R('quest indicator data', '%s (%s%s)' % (how, hit['tag'], ' during ' + ', '.join(hit['events']) if hit['events'] else ''), [point('mark', hit['p'])], landmark=True, pivot=hit['pivot'])

    def own_level(s, v, sw):
        if not v['own']: return
        ps = [p for p in s.b.plots if p.name.lower() == v['level'].lower()]
        if not ps: return
        p = v['plot']
        # The dump holds each copy of a level under one name: this copy's actors are those round its foundation.
        mine = [a for a in s.b.bylevel[v['level'].lower()] if a.cls not in ('WorldSettings', 'LevelBounds') and min(ps, key=lambda q: math.hypot(q.org[0] - a.p[0], q.org[1] - a.p[1])) is p]
        if any(t.startswith('Athena.Location.Meta.BirthdayCake.') for t in v['tags']):
            c = [a.p for a in mine if a.name.startswith('BP_BGACSpawner_BDay_')]
            if len(c) == 1: return R("its own level's plot", "the spawner of its cake's slices", [point(p.name, c[0])], landmark=True)
        w = name_words(v['subj'][0])
        if any(t.startswith('Athena.Quests.') for t in v['tags']) and says_enough(w):
            th = [a.p for a in mine if sequence(words(a.cls), w)]
            if th:
                b = Box()
                for q in th: b.add(q)
                m = b.mid(); top = (m[0], m[1], b.hi[2])
                return R("its own level's plot", 'the top of the %d *%s* actors of its own level' % (len(th), v['subj'][0]), [point(p.name, top)], landmark=True)
            t = s.turned_with_level(v, mine, p)
            if t: return R("its own level's plot", 'the %d actors of its own level that stand turned %.0f as it was saved' % (t[2], t[0]), [point(p.name, t[1])], landmark=True, pivot=True, yaw=t[0], unscaled=True)
        thing = None
        solid = [a.p for a in mine if not re.search(NOT_BUILDING, a.cls)]
        if solid:
            k = len(solid) // 50
            ax = [sorted(q[i] for q in solid) for i in range(3)]
            thing = Box([a[k] for a in ax], [a[len(a) - 1 - k] for a in ax])
        return R("its own level's plot", 'the plot its own level streams in' + (', its building actors at %s - %s' % (at(thing.lo), at(thing.hi)) if thing else ''), [point(p.name, p.org)], landmark=True, pivot=True, yaw=p.yaw, thing=thing)

    def turned_with_level(s, v, mine, p):
        """FindTurnedWithLevel: the yaw, the actor's place and the number of actors turned as the volume was saved."""
        e = v['ext']; four = 4 * sum(x * x for x in e); ab = 8 * e[0] * e[1]
        k = (v['size'] - four) / ab if ab > 0 else 0
        if not .02 < k <= 1.0001: return
        th = math.degrees(math.asin(min(k, 1))) / 2
        solid = [a for a in mine if not re.search(NOT_BUILDING, a.cls)]
        off = lambda a: (lambda y: min(abs(y - th), abs(y - 90 + th)))((a.yaw - p.yaw) % 90)
        turned = [a for a in solid if off(a) <= .5]
        if len(turned) * 2 <= len(solid) or not turned: return
        c = collections.Counter(round(a.yaw) % 360 for a in turned); best = max(c.values())
        yaw = next(a.yaw for a in turned if c[round(a.yaw) % 360] == best)
        b = Box()
        for a in turned: b.add((*rot(a.p[0] - p.org[0], a.p[1] - p.org[1], -yaw), a.p[2]))
        floor = min((a.p[2] for a in solid if re.match(r'Tiered_|Athena_Ammo', a.cls)), default=None)
        m = b.mid(); d = rot(m[0] - v['org'][0], m[1] - v['org'][1], yaw)
        z = (floor + e[2] if floor is not None else m[2]) - v['org'][2]
        return yaw, (p.org[0] + d[0], p.org[1] + d[1], z), len(turned)

    def end_place(s, v, sw):
        e = s.end_of(v)
        if not e or len(sw) < 2 or e[0] not in s.placed: return
        c = [a for k, w in s.b.cwords.items() if names(w, sw) for a in s.b.classes[k] if any(b.xy(*a.p[:2]) for b in s.placed[e[0]])]
        if c:
            a = (max if e[1] else min)(c, key=lambda a: a.p[2])
            return R('things in a placed volume', 'the %s %s in %s' % ('highest' if e[1] else 'lowest', a.cls, e[0]), [actor_place(a)], landmark=True)

    def same_tag(s, v, sw):
        t = v['tags'][0] if v['tags'] else ''
        if t == 'Athena.Quests.Location.SlurpVat': ps = [actor_place(a) for a in s.b.real if 'Vat' in a.name and 'vat' in words(a.name)]
        elif t == 'Athena.Location.Quest.SmokeStack.Bottom': ps = [actor_place(a) for a in s.b.classes.get('BGA_Vortex_Area_Effect_CoolingTower_C', [])]
        else: return
        if len(ps) != len(s.same[t]): return
        ps.sort(key=lambda p: p.org[:2]); i = s.same[t].index(v)
        return R('actor names', '%s, no. %d of %d by position' % (ps[i].name, i + 1, len(ps)), [ps[i]], landmark=True, pivot=t.endswith('SlurpVat'))

    def mesh_actors(s, prefix, levels):
        """MeshActorsOf: (mesh, level, Box) of the plain mesh actors, the mesh's box turned as FRotationMatrix does, with the actor's own yaw in the world."""
        found = []
        for f in sorted(glob.glob(s.b.folder + '/json/*%s*.json' % levels)):
            lv = os.path.basename(f)[:-5]
            for e in json.load(open(f, encoding='utf-8')):
                m = re.search(r"'(?:.*[./])?(%s\w*)'" % prefix, str((e.get('Properties', {}).get('StaticMesh') or {}).get('ObjectName')))
                mesh = m and next((x for x in s.b.js(m.group(1)) or [] if x['Type'] == 'StaticMesh'), None)
                if not mesh: continue
                B, o = mesh['Properties']['ExtendedBounds'], e['Outer']
                o = (o['ObjectName'] if isinstance(o, dict) else o).split('.')[-1].rstrip("'")
                a = next((a for a in s.b.bylevel[lv.lower()] if a.name == o), None)
                if not a: continue
                q, k = e['Properties'].get('RelativeRotation') or {}, e['Properties'].get('RelativeScale3D') or dict(X=1, Y=1, Z=1)
                pi, ro, ya = math.radians(q.get('Pitch', 0)), math.radians(q.get('Roll', 0)), math.radians(a.yaw)
                X = (math.cos(pi), 0, math.sin(pi))
                Y = (math.sin(ro) * math.sin(pi), math.cos(ro), -math.sin(ro) * math.cos(pi))
                Z = (-math.cos(ro) * math.sin(pi), math.sin(ro), math.cos(ro) * math.cos(pi))
                ax = [(x * math.cos(ya) - y * math.sin(ya), x * math.sin(ya) + y * math.cos(ya), z) for x, y, z in (X, Y, Z)]
                c = [a.p[i] + sum(B['Origin'][n] * k[n] * w[i] for n, w in zip('XYZ', ax)) for i in range(3)]
                h = [sum(abs(B['BoxExtent'][n] * k[n] * w[i]) for n, w in zip('XYZ', ax)) for i in range(3)]
                found.append((m.group(1), lv, Box([c[i] - h[i] for i in range(3)], [c[i] + h[i] for i in range(3)])))
        return found

    def sentinel_head(s, v, sw):
        n, num, fam = v['subj']
        if fam != 'Athena.Quests.SentDance': return
        heads, nums = [], s.fam[fam]['nums']
        for m, lv, b in s.mesh_actors('S_Hightower_Head', '_Hightower_Robot_'): heads.append(point(m, (*b.mid()[:2], b.hi[2])))
        if len(heads) != len(nums): return
        heads.sort(key=lambda p: p.org[:2]); i = nums.index(num)
        return R('actor names', "the top of the Sentinel's head no. %d of %d by position" % (i + 1, len(heads)), [heads[i]], landmark=True)

    def quest_mesh(s, v, sw):
        """FindQuestMesh."""
        things = []
        if 'Athena.Quests.Wasabi.HeadActivate' in v['tags']:
            heads = {lv for m, lv, b in s.mesh_actors('S_Hightower_Head', '_Hightower_Robot_')}
            headless = [lv for m, lv, b in s.mesh_actors('S_Hightower_Body', '_Hightower_Robot_') if lv not in heads]
            if len(headless) == 1: things = s.mesh_actors('Hightower_CableSet', headless[0])
        elif 'Athena.Quests.OnyxLand' in v['tags']:
            things = s.mesh_actors('S_Hightower_Landmark_PantherStatue_0', '_PantherMonument_')
        if len(things) == 1: return R('actor names', 'the middle of ' + things[0][0], [point(things[0][0], tuple(things[0][2].mid()))], landmark=True)

    def dooms_vault(s):
        """DoomsVault: its middle."""
        lv = {a.level for a in s.b.classes.get('BGA_Athena_Keycard_Lock_Date_C', [])}
        x = Box()
        for a in s.b.bylevel[next(iter(lv)).lower()] if len(lv) == 1 else ():
            if a.cls.startswith('Apollo_Vault_'): x.add(a.p)
        return tuple(x.mid()) if x.lo else None

    def quest_room(s, v, sw):
        """FindQuestRoom."""
        if 'Athena.Quests.Vault.DoomsDomain' in v['tags'] and s.dooms_vault():
            return R('actor names', "the vault behind Doom's keycard lock", [point('the Vault of Doom', s.dooms_vault())], landmark=True)
        rooms = dict(Main=(-1280, 1024, -192), Entry=(0, 1024, -192), Lift=(-1024, 2048, -192), Armory=(-2048, 2048, -192))
        room = next((m for r, m in rooms.items() if 'Athena.Quests.Location.TomatoHouse.Lettuce.' + r in v['tags']), None)
        for p in s.b.plots if room else ():
            if not sequence(p.words, ['sl', 'house']): continue
            for a in s.b.classes.get('Apollo_HighTower_SLC_ArmorCase_01_C', []):
                x, y = rot(a.p[0] - p.org[0], a.p[1] - p.org[1], -p.yaw)
                if a.level.lower() != p.name.lower() or abs(x + 2048) > 256 or abs(y - 2048) > 256 or abs(a.p[2] - p.org[2] + 192) > 192: continue
                d = rot(room[0], room[1], p.yaw)
                m = (p.org[0] + d[0], p.org[1] + d[1], p.org[2] + room[2])
                return R('actor names', "its room in the lake house's cellar", [point(p.name, m)], landmark=True, pivot=True, yaw=p.yaw)

    def numbered(s, v, n, num, fam):
        """FindNumberedThing: the plot or actor that has the volume's own number in its name."""
        if num <= 0 or not fam: return
        c = [Place(p.name, Box(p.box.mid()[:2] + [p.org[2]], p.box.mid()[:2] + [p.org[2]]), p.org) for p in s.b.plots if number_of(words(p.name), n.lower()) == num]
        kind, g = 'plot', fam.split('.')
        if not c and len(g) > 1:
            w, thing, kind = words(g[-2]) + words(n), (g[-2] + n).lower(), 'actor'
            c = [point(a.name, a.p) for k, cw in s.b.cwords.items() if names(cw, w) for a in s.b.classes[k] if number_of(words(a.name), thing) == num]
        if len(c) == 1: return R('its own number', 'the %s with its number (%s)' % (kind, c[0].name), c, landmark=True)

    def landmark(s, v, n):
        if not any(t.lower().startswith('athena.location.unnamedpoi.') for t in v['tags']): return
        k = n.lower(); T = s.b.terrain
        def r(p, src): return R('landmarks', src, [point('landmark', p)], landmark=True)
        def low(a): return (median([x.p[0] for x in a]), median([x.p[1] for x in a]), min(x.p[2] for x in a))
        top = lambda c, tile='': max((a for a in T if a.cls == c and (not tile or '_Sub_' + tile in a.level)), key=lambda a: a.p[2], default=None)
        for key, cls, tile in (('mounth7', 'BP_Apollo_SnowSmoke_C', 'H7'), ('tallestmountain', 'Apollo_Flagpole_01_C', ''), ('chair', 'Athena_Prop_Living_EasyChair_02_C', '')):
            if k == key and top(cls, tile): return r(top(cls, tile).p, 'the highest ' + cls)
        if k == 'captaincarpstruck':
            c = min(((math.hypot(a.p[0] - g.p[0], a.p[1] - g.p[1]), a) for a in T if a.cls == 'Car_SemiTruck_ContainerB_C' for g in T if 'Carp_Sign' in g.cls), key=lambda x: x[0], default=None)
            if c and c[0] < 2000: return r(c[1].p, "the truck by the Cap'n Carp sign")
        if k == 'highhoop':
            h = s.b.classes.get('B_BasketballHoopWithMinigame_TALL_C', [])
            if len(h) == 1:
                c = [p for p in s.b.plots if not p.tile and p.box.xy(*h[0].p[:2])]
                p = min(c, key=lambda p: p.box.ext()[0] * p.box.ext()[1]).org if c else h[0].p
                return r(p, 'the court of the tall basketball hoop')
        if k == 'trophy':
            c = [p for p in s.b.plots if {'poi', 'crater'} <= set(p.words)]
            if len(c) == 1: return r(c[0].org, "the crater's plot (%s)" % c[0].name)
        only = lambda cls: next(iter({a.level for a in s.b.classes.get(cls, [])}), None) if len({a.level for a in s.b.classes.get(cls, [])}) == 1 else None
        plot = lambda lv: next((p for p in s.b.plots if p.name == lv), None)
        if k == 'datehouse' and plot(only('Apollo_HighTower_DateThrone_C')):
            p = plot(only('Apollo_HighTower_DateThrone_C'))
            z = [a.p[2] for a in s.b.bylevel[p.name.lower()] if a.cls not in ('LevelBounds', 'LODActor', 'WorldSettings')]
            return r((*p.box.mid()[:2], (min(z) + max(z)) / 2), "the house with Doom's throne (%s)" % p.name)
        if k == 'dateroom' and s.dooms_vault(): return r(s.dooms_vault(), "the vault behind Doom's keycard lock")
        if k == 'heroespark':
            c = [p for p in s.b.plots if {'landmark', 'park'} <= set(p.words)]
            if len(c) == 1: return r(c[0].org, "the park's plot (%s)" % c[0].name)
        if k in ('bshop', 'booshop'):
            c = [p for p in s.b.plots if {'poi', 'superstore'} <= set(p.words)]
            if len(c) == 1: return r((*c[0].box.mid()[:2], c[0].org[2]), "the megastore's plot (%s)" % c[0].name)
        if k == 'tomatosphere':
            land = [(m, b) for m, lv, b in s.mesh_actors('SM_Apollo_SL_', '_POI_Sphere_Disk_') if min(b.ext()[:2]) > 30000]
            if land: return r(land[0][1].mid(), 'the land that came with Stark Industries (%s)' % land[0][0])
        if k == 'tomatohouse':
            of = lambda w: [p for p in s.b.plots if sequence(p.words, ['sl', w])]
            garden, dock, houses = of('garden'), of('dock'), of('house')
            if garden and dock and houses:
                p = min(houses, key=lambda p: math.dist(p.org, garden[-1].org))
                x = Box()
                for q in (p, garden[-1], dock[-1]): x.add(q.box.lo); x.add(q.box.hi)
                return r((*x.mid()[:2], p.org[2]), 'the lake house with its garden and dock (%s)' % p.name)
        if k == 'boatsales' and plot(only('Apollo_AlotOAuto_Sign_C')):
            p = plot(only('Apollo_AlotOAuto_Sign_C'))
            x = r(p.org, 'the plot with the used-car signs (%s)' % p.name); x.pivot = True
            return x
        if k == 'toilettitan':
            best, kinds = [], 1
            for a in T:
                if 'Toilet' not in a.cls: continue
                near = [o for o in T if 'Bathroom' in o.cls and math.hypot(o.p[0] - a.p[0], o.p[1] - a.p[1]) < 1500]
                if len({o.cls for o in near}) > kinds: kinds, best = len({o.cls for o in near}), near
            if best: return r(low(best), 'the bathroom fittings of %d kinds' % kinds)

    def by_name(s, v, n, num, fam, sw):
        b, bit = s.b, v['bit'] if s.b.mask else 0
        biome = any(t.startswith('Athena.Location.Biome.') for t in v['tags'])
        fw, F, key = name_words(v['facing']), s.fam.get(fam), n.lower()
        size = len(F['nums']) if F else 0
        rank = F['nums'].index(num) if F and num in F['nums'] else -1
        own, pm = max(v['oe'][:2]), max(v['ext'][:2])
        margin = max(F['margin'], own) if F else own
        def plots(w, free):
            return [p for i, p in enumerate(b.plots) if not p.tile and (names(p.words, w) if len(w) > 1 else w[0] in p.words) and not (free and s.namedby[i] - {key})]
        def actors(w, exact): return [actor_place(a) for c, cw in b.cwords.items() if (w[0] in cw if exact else names(cw, w)) for a in b.classes[c]]
        S = []
        several = len(sw) > 1
        if several: S.append(('plots of levels named *%s*' % '*'.join(sw), plots(sw, False), False, 'level names'))
        if says_enough(fw): S.append(('plots of levels named for its name "%s"' % v['facing'], plots(fw, False), False, 'its map name'))
        if not biome and says_enough(sw): S.append(('actors of classes named *%s*' % '*'.join(sw), actors(sw, False), True, ''))
        if not biome and says_enough(fw): S.append(('actors of classes named for its name "%s"' % v['facing'], actors(fw, False), True, ''))
        if not several or len(sw[0]) >= 3: S.append(('plots of levels named *%s*' % sw[0], plots(sw[:1], True), False, 'level names'))
        if several and bit and len(sw[-1]) >= 4:
            S.append(('plots of levels named *%s*' % sw[-1], plots(sw[-1:], True), False, 'level names'))
            if not biome: S.append(('actors of classes named *%s*' % sw[-1], actors(sw[-1:], True), True, ''))
        tried = []
        for src, ps, act, kind in S:
            if not ps: continue
            if bit:
                ps = [p for p in ps if b.in_region(p.org[0], p.org[1], bit)]
                if not ps: tried.append(src + ': none in its region'); continue
            if len(ps) > 512: tried.append('%s: %d places' % (src, len(ps))); continue
            if not act and not F and bit and not biome:
                poi = [p for p in ps if 'poi' in p.words]
                if len(poi) == 1: return R('level names', 'the POI plot of ' + src, [point(poi[0].name, poi[0].org)], landmark=True, pivot=True)
            if not act: ps = innermost(ps)
            G = groups_of(ps, margin if act else pm)
            for e in (F['ends'] if F else ()): G = [g for g in G if not any(x.xy(*centre(g)[:2]) for x in s.placed.get(e, []))]
            if key == 'noswimming' and act and len(G) > size:
                G = [g for g in G if not ('yacht' in words(g[0].level) or {'teddy', 'base'} <= set(words(g[0].level)))]
            def leave_known(g):
                g = list(g)
                for k in (F['known'] if F else ()):
                    if len(g) <= size: break
                    d, i = min((math.hypot(centre(x)[0] - k[0], centre(x)[1] - k[1]), i) for i, x in enumerate(g))
                    if d < margin * 2: g.pop(i)
                return g
            G = leave_known(G)
            if F and len(G) != size and act:
                by = collections.OrderedDict()
                for p in ps: by.setdefault(p.name, []).append(p)
                for c, cp in by.items():
                    g = leave_known(groups_of(cp, margin))
                    if len(g) == size: G = g; src += ' (%s)' % c; break
            if (len(G) != size or rank < 0) if F else len(G) != 1:
                tried.append('%s: %d places%s' % (src, len(G), ' for the %d of its set' % size if F else ' apart')); continue
            i = 0
            if F:
                G.sort(key=lambda g: centre(g)[:2]); i = rank
                if not act:
                    m = [k for k, g in enumerate(G) if any(len(w) > 1 and w.isdigit() and int(w) == num for w in words(g[0].name))]
                    if len(m) == 1: i = m[0]; v['numbered'] = G[i][0].name
                src += ', no. %d of %d' % (i + 1, size)
            c = G[i]
            if not act: return R(kind, src, c)
            m = [median([p.org[0] for p in c]), median([p.org[1] for p in c]), min(p.org[2] for p in c)]
            if key == 'noswimming': d = rot(0, -own * .5, c[0].yaw); m = [m[0] + d[0], m[1] + d[1], m[2]]
            return R('actor classes', '%s (%d of %s)' % (src, len(c), c[0].name), [point(c[0].name, m)], landmark=True)
        if not F and bit and not biome:
            bt, named = [], 0
            for w in sw:
                x = [p for p in plots([w], True) if b.in_region(p.org[0], p.org[1], bit)] if len(w) >= 3 else []
                bt += x; named += bool(x)
            if several and named == len(sw) == len(bt) and len(groups_of(bt, pm)) == 1:
                c = centre(bt)
                return R('level names', 'the middle of the %d plots in its region that name it' % len(bt), [point(' + '.join(p.name for p in bt), (c[0], c[1], bt[0].org[2]))], landmark=True)
            poi = [p for p in b.plots if 'poi' in p.words and not p.tile and b.in_region(p.org[0], p.org[1], bit)]
            if len(poi) == 1: return R('level names', 'the only POI plot in its region', [point(poi[0].name, poi[0].org)], landmark=True, pivot=True)
        if biome and key == 'starterisland' and b.classes.get('FortPlayerStartWarmup'):
            x = Box()
            for a in b.classes['FortPlayerStartWarmup']: x.add(a.p)
            m = x.mid(); return R('actor classes', "the middle of the warmup's player starts", [point('FortPlayerStartWarmup', (m[0], m[1], x.lo[2]))], landmark=True)
        if biome and len(key) >= 8 and key.endswith('land'):
            c = [(p[0].ext()[0] * p[0].ext()[1], k, p[0]) for k, p in s.placed.items() if k.endswith(key[:-4])]
            if c: a = max(c, key=lambda x: x[0]); return R('things in a placed volume', 'round ' + a[1], [point(a[1], a[2].mid())], landmark=True, pivot=True)
        if not F and bit and b.regions.get(bit):
            q = [b.world_of(i) for i in b.regions[bit]]
            x, y = sum(p[0] for p in q) / len(q), sum(p[1] for p in q) / len(q)
            z = median([a.p[2] for a in b.terrain if b.in_region(a.p[0], a.p[1], bit)])
            return R('discovery mask', 'the middle of its region %d (%d pixels); %s' % (bit, len(q), '; '.join(tried)), [point('region', (x, y, z))], landmark=True)
        return R(reason='nothing names it' + ('; ' + '; '.join(tried) if tried else ''))

    def kind_in_place(s, v):
        for tag in v['tags']:
            g = tag.split('.')
            if len(g) < 4 or g[:2] != ['Athena', 'Quests']: continue
            g = [x for x in g[2:] if x != 'Location']
            for i in range(1, len(g)):
                key = ''.join(g[i:]).lower()
                if key not in s.placed: continue
                tw = name_words('_'.join(g[:i]))
                if not tw: continue
                if tw == ['under'] and v['size'] > 0:
                    br = s.placed[key][0]; m = br.mid(); top = s.pivots.get(key, m)[2] - 576; h = top - br.lo[2]
                    flat = v['size'] - h * h; w, d = br.hi[0] - br.lo[0], br.hi[1] - br.lo[1]
                    if h <= 0 or flat <= 0: continue
                    k = min(1, math.sqrt(flat / (w * w + d * d)))
                    return R('things in a placed volume', 'below %s\'s deck' % key, [Place(key, Box((m[0] - w * k / 2, m[1] - d * k / 2, br.lo[2]), (m[0] + w * k / 2, m[1] + d * k / 2, top)), m)], exact=True)
                for box in s.placed[key]:
                    ps = [actor_place(a) for c, cw in s.b.cwords.items() if sequence(cw, tw) for a in s.b.classes[c] if box.xy(*a.p[:2])]
                    room = Box()
                    for p in ps: room.add(p.org)
                    if room.lo and v['size'] > 0 and min(room.ext()) > 0 and v['size'] <= room.diag2() <= 4 * v['size']:
                        m, k = room.mid(), math.sqrt(v['size'] / room.diag2()); e = [x * k for x in room.ext()]
                        return R('things in a placed volume', 'inside the %s in %s' % ('_'.join(g[:i]), key), [Place(key, Box([a - x for a, x in zip(m, e)], [a + x for a, x in zip(m, e)]), m)], exact=True)
                    ps += [p for p in s.b.plots if sequence(p.words, tw) and not p.tile and box.xy(*p.org[:2])]
                    if ps: return R('things in a placed volume', 'the %s in %s' % ('_'.join(g[:i]), key), ps, inplace=True)

    def turn_of(s, v, piv, ext, org):
        long = lambda a, b: max(a, b) >= min(a, b) * 1.5
        if long(ext[0], ext[1]):
            c = [(math.hypot(p.org[0] - piv[0], p.org[1] - piv[1]), i) for i, p in enumerate(s.b.plots) if 'poi' in p.words and not p.tile]
            c = min((x for x in c if x[0] < 4000), default=None)
            if c:
                e = s.b.plots[c[1]].box.ext()
                if long(e[0], e[1]) and (e[0] > e[1]) != (ext[0] > ext[1]): return 90.0
        if v['bit'] <= 0 or not s.b.mask: return 0.0
        def share(yaw):
            n = 0
            for i in range(24):
                for j in range(24):
                    q = rot(org[0] + ext[0] * ((i + .5) / 12 - 1), org[1] + ext[1] * ((j + .5) / 12 - 1), yaw)
                    n += s.b.in_region(piv[0] + q[0], piv[1] + q[1], v['bit'])
            return n / 576
        if share(0) >= .2: return 0.0
        best, bs = 0.0, .5
        for y in (180.0, 90.0, 270.0):
            if share(y) > bs: best, bs = y, share(y)
        return best

    def box_of(s, v, r):
        ext = v['ext']; known = ext[0] > 0 and ext[1] > 0
        cov = Box()
        for p in r.places: cov.join(p.box)
        reach = cov.ext()
        beyond = not known or reach[0] > ext[0] * 2 or reach[1] > ext[1] * 2
        if len(r.places) > 1 and beyond and not r.inplace:
            g = len(groups_of(r.places, max(ext[:2]) if known else 0))
            if g > 1: r.reason = 'the %s give %d places in %d groups' % (r.src, len(r.places), g); return None
        cube = math.sqrt(max(v['size'], 0) / 12)
        own, org = (v['ext'], v['org']) if r.unscaled else (v['oe'] if known else [cube] * 3, v['oo'])
        r.turn, r.moved = 0.0, None
        if r.exact: return r.places[0].box
        if r.inplace: return Box([a - e for a, e in zip(cov.lo, own)], [a + e for a, e in zip(cov.hi, own)])
        if r.landmark:
            L = r.places[0].box.lo
            off = org if r.pivot and known else [0, 0, 0]
            t = transform_of(v)
            r.turn = 0.0 if not known else t['yaw'] if t else r.yaw if r.yaw else s.turn_of(v, L, own, off) if r.pivot else 0.0
            ax, ay = rot(own[0], 0, r.turn), rot(0, own[1], r.turn)
            h = (abs(ax[0]) + abs(ay[0]), abs(ax[1]) + abs(ay[1]), own[2])
            o = rot(off[0], off[1], r.turn); m = (L[0] + o[0], L[1] + o[1], L[2] + org[2])
            b = Box([a - x for a, x in zip(m, h)], [a + x for a, x in zip(m, h)])
            if r.thing:
                mv = [0 if tl >= lo and th <= hi else (tl + th - lo - hi) / 2 for lo, hi, tl, th in zip(b.lo, b.hi, r.thing.lo, r.thing.hi)]
                if any(mv): r.moved = mv; b = Box([a + x for a, x in zip(b.lo, mv)], [a + x for a, x in zip(b.hi, mv)])
            return b
        e = (max(ext[0], reach[0]), max(ext[1], reach[1]), ext[2] if ext[2] > 0 else max(reach[2], 1000))
        m = cov.mid(); base = cov.lo[2]
        b = Box((m[0] - e[0], m[1] - e[1], base - e[2] * .5), (m[0] + e[0], m[1] + e[1], base + e[2] * 1.5))
        mappoi = any(re.match(r'Athena\.Location\.(POI|UnnamedPOI)\.', t, re.I) for t in v['tags'])
        if mappoi and v['large'] ** 2 > b.diag2() and known and len(r.places) == 1 and r.places[0].foundation:
            z = r.places[0].org[2] + v['org'][2]; b.lo[2], b.hi[2] = z - ext[2], z + ext[2]
        return b

    def run(s):
        # Core's order. The sets by signs in streamed levels see every level here, as they do when the match starts.
        for v in s.vols:
            r = s.resolve(v); v['r'] = r
            v['box'] = s.box_of(v, r) if r.places else None
            if not v['box']: v['kind'] = ''; continue
            v['kind'] = r.kind
            v['visit3d'] = v['large'] ** 2 > v['box'].diag2()
            for t in v['tags']:
                k = place_key(t)
                if k:
                    s.placed[k].append(v['box'])
                    if r.pivot: s.pivots[k] = r.places[0].box.lo


# ---------------------------------------------------------------- the checks
EXACT = {'its own number', 'quest indicator data', "its own level's plot", 'plot tags', "12.61's own transforms"}


def check(b, v):
    """What else in the build speaks for or against a place: (for, against) as short texts."""
    f, a, box, r = [], [], v['box'], v['r']
    v['epic'] = []
    m, e = box.mid(), box.ext()
    v['loot'] = sum(box.has(x.p) or (not v['visit3d'] and box.xy(*x.p[:2])) for x in b.loot)
    if v['bit'] and b.regions.get(v['bit']):
        px = [b.world_of(i) for i in b.regions[v['bit']]]
        share = sum(box.xy(*p) for p in px) / len(px)
        n = sum(b.in_region(box.lo[0] + (i + .5) * e[0] / 12, box.lo[1] + (j + .5) * e[1] / 12, v['bit']) for i in range(24) for j in range(24)) / 576
        v['mask'] = share
        # Another volume with the same bit at another water level can have the region: then it says nothing.
        if share >= .5 or n >= .5: f.append('%.0f%% of its map region in the box' % (share * 100))
        elif share < .15 and n < .15: (v['epic'] if v['kind'] in EXACT else a).append('its map region %d is elsewhere (%.0f%% in the box)' % (v['bit'], share * 100))
        elif share or n: f.append('part (%.0f%%) of its map region in the box' % (share * 100))
    sw = name_words(v['subj'][0])
    if says_enough(sw):
        plots = [p for p in b.plots if not p.tile and p.actor[1] not in b.dynamic and 'poi' in p.words and names(p.words, sw)]
        if plots and r.kind not in ('level names',):
            near = [p for p in plots if box.xy(*p.org[:2]) or box.xy(*p.box.mid()[:2])]
            if near: f.append('its plot %s is in it' % near[0].name)
            # A place with a volume for each water level floats, and the levels only have where it starts (13.00's Fortilla).
            elif v['kind'] in EXACT and v['events'] and sum(set(o['tags']) == set(v['tags']) for o in b.volumes) > 1: pass
            elif v['subj'][2] == '' and len(groups_of(plots, 2000)) == 1: a.append('its plot %s is outside' % plots[0].name)
        # The only plot named by the whole tag, whatever the level is (12.60's PipePerson: its quest row is 600 m from the pipe man).
        if v['kind'] == 'quest indicator data' and len(sw) > 1 and not v['subj'][2] and not v['events']:
            whole = innermost([p for p in b.plots if not p.tile and p.actor[1] not in b.dynamic and names(p.words, sw)])
            c = centre(whole) if whole and len(groups_of(whole, max(v['ext'][:2]))) == 1 else None
            if c and not box.xy(*c[:2]): a.append('the only plot named for it, %s, is %.0f away' % (whole[0].name, math.dist(c[:2], m[:2])))
        if r.kind != 'actor classes':
            c = [x for k, w in b.cwords.items() if names(w, sw) for x in b.classes[k] if 'Spawner' not in k]
            inside = [x for x in c if box.xy(*x.p[:2])]
            if inside: f.append('%d %s in it' % (len(inside), inside[0].cls))
        # The place's own loot: the loot in the levels named for it and in what those stream. All of it belongs in the box.
        own = [] if v['visit3d'] else [x for l, xs in b.lootby.items() if names(words(l), sw) for x in xs] if v['level'].find('LocationVolumes') >= 0 and not any(t.startswith('Athena.Quests') for t in v['tags']) else []
        if v['own']: own = [] if v['visit3d'] or not v['plot'] else [x for x in b.lootby.get(v['level'], []) if min((p for p in b.plots if p.name == v['plot'].name), key=lambda p: math.hypot(p.org[0] - x.p[0], p.org[1] - x.p[1])) is v['plot']]
        if own:
            got = sum(box.xy(*x.p[:2]) for x in own); v['ownloot'] = (got, len(own))
            if got * 2 >= len(own): f.append('%d of its %d chests and ammo boxes in it' % (got, len(own)))
            elif len(own) > 2: (f if v['events'] and got > 20 else a).append('only %d of the %d chests and ammo boxes of its levels in it' % (got, len(own)))
    for t in v['tags']:
        p = b.rows.get(t)
        if p and not r.pivot and not v['events'] and not box.xy(*p[:2]): a.append('its row of the quest location table is outside')
    return f, a


def verdict(b, v):
    if not v['box']: return 'missing', v['r'].reason
    f, a = check(b, v)
    v['for'], v['against'] = f, a
    if a: return 'guessed', '; '.join(a) + (' (but ' + '; '.join(f) + ')' if f else '')
    if v.get('plot') and v['plot'].actor[1] in b.dynamic: f.append('the map moves its plot when a match runs: this position is only the one in the level')
    if v['kind'] in EXACT: return 'right', '; '.join(f)
    if v.get('numbered'): return 'right', '; '.join(['its level %s has its number' % v['numbered']] + f)
    if any('map region' in x for x in f) and v['kind'] != 'discovery mask': return 'right', '; '.join(f)
    return 'guessed', '; '.join(f) or 'nothing else confirms it'


def find_athena(b, given):
    c = [given] if given else ['%s/%s/athena.json' % (g, b.info['cl']) for g in SETTINGS.get('gamedata', []) if b.info.get('cl')]
    return next((x for x in c if os.path.exists(x)), None)


def challenges(b, path):
    """{tag: {quest: what it asks}} for this season's quests (their own inline conditions, or their row in Core-Backend's
    objectiveStats), and {tag: {row}} for all the table's rows."""
    b.granted = {}
    now, old = collections.defaultdict(dict), collections.defaultdict(set)
    rx = re.compile(r'Athena\.(?:Location|Quests)\.[A-Za-z0-9_.\-]+')
    stats = json.load(open(path, encoding='utf-8'))['objectiveStats'] if path else {}
    stats = {k.lower(): ' '.join(str(x.get(y) or '') for y in ('sourceTags', 'targetTags', 'contextTags', 'condition')) for k, x in stats.items() if x}
    for k, t in stats.items():
        for tag in rx.findall(t): old[tag].add(k)
    files = glob.glob(b.folder + '/json/quests/*.json')
    if not files: b.notes.append("this season's quests are not read: which challenges need a place is not checked")
    if not path: b.notes.append('no athena.json for this build: quests that count by the stat table are not checked')
    for f in files:
        n = os.path.basename(f)[:-5]
        # A quest's own gameplay effect or ability gives such a tag when its condition is met (landing at a place).
        if n.startswith(('GE_', 'GAS_', 'GA_')):
            for t in rx.findall(open(f, encoding='utf-8').read()): b.granted.setdefault(t, n)
        for e in json.load(open(f, encoding='utf-8')):
            if e.get('Type') != 'FortQuestItemDefinition' or not re.search(r'_s0?%d(_|$)' % b.season, e['Name'].lower()): continue
            for o in e.get('Properties', {}).get('Objectives') or []:
                text = [stats.get(str((h or {}).get('RowName')).lower(), '') for h in [o.get('ObjectiveStatHandle')] + (o.get('AlternativeStatHandles') or [])]
                for i in o.get('InlineObjectiveStats') or []:
                    text += [c['Tag']['TagName'] for c in i.get('TagConditions') or [] if c.get('Require', True)] + [i.get('Condition') or '']
                ask = (o.get('Description') or {}).get('SourceString', '')
                for t in rx.findall(' '.join(text)):
                    # Athena.Quests.HitHeadshots is an event, not a place.
                    if t.startswith('Athena.Location.') or '.Location' in t or t in b.voltags: now[t][e['Name'].lower()] = ask
    return now, old


# ---------------------------------------------------------------- the report
def tag_rows(b, now, old, show_all):
    """One row per tag the build knows."""
    under = lambda t, vt: vt.lower() == t.lower() or vt.lower().startswith(t.lower() + '.')
    voltags = b.voltags
    tags = collections.defaultdict(set)
    for t in voltags: tags[t].add('volume')
    for q in b.quest: tags[q['tag']].add('map entry' if q['entry'] else 'table row')
    for t in now: tags[t].add('challenge')
    if show_all:
        for t in old: tags[t].add('old challenge')
    out = []
    for t in sorted(tags):
        vs = [v for v in b.volumes if any(under(t, x) for x in v['tags'])]
        acts = [a for x, l in b.tagged.items() if under(t, x) for a in l]
        ch = sorted(now.get(t, ()))
        if vs:
            w = [v['verdict'][0] for v in vs]
            verd = 'missing' if all(x == 'missing' for x in w) else 'right' if all(x == 'right' for x in w) else 'guessed'
            why = '; '.join(dict.fromkeys(v['verdict'][1] for v in vs if v['verdict'][0] != 'right' and v['verdict'][1])) if verd != 'right' else ''
        elif acts: verd, why = 'right', 'no volume: %d actors carry it (%s)' % (len(acts), acts[0].cls)
        elif t in b.rows or any(q['tag'] == t for q in b.quest): verd, why = ('missing', 'a challenge needs it, but only a map mark has it') if ch else ('right', 'only a map mark; no volume or challenge needs one')
        elif t in b.granted: verd, why = 'right', 'not a place: %s gives it' % b.granted[t]
        elif ch: verd, why = 'missing', 'no volume and no actor of this build has it'
        else: verd, why = 'right', 'an old season\'s, not on this map'
        out.append(dict(tag=t, known=sorted(tags[t]), volumes=vs, actors=len(acts), challenges=ch, verdict=verd, why=why))
    return out


def compare_log(b, path):
    out = []
    text = open(path, encoding='utf-8', errors='replace').read()
    num = r'\((-?\d+), (-?\d+), (-?\d+)\)'
    L = collections.defaultdict(list)
    for m in re.finditer(r'POI: (Athena\.\S.*?) at %s - %s from (.*)' % (num, num), text):
        g = m.groups(); L[g[0].replace(' ', '')].append(([float(x) for x in g[1:4]], [float(x) for x in g[4:7]], g[7]))
    if not L: return ['the log has no "POI: ... at ... from" lines (the island was not loaded, or an older Core)']
    key = lambda t: ','.join(sorted(x for x in re.split(r'[,|\s]+', t) if x))
    L = {key(k): v for k, v in L.items()}
    dist = lambda x, lo, hi: max(abs(p - q) for p, q in zip(x[0] + x[1], list(lo) + list(hi)))
    by = collections.defaultdict(list)
    for v in b.volumes: by[key(' '.join(v['tags']))].append(v)
    same = moved = 0; notes = collections.defaultdict(list)
    for k, vs in by.items():
        # Several volumes share a tag (one per water level, the five barns): the nearest pairs first.
        lines, left = list(L.get(k, [])), list(vs)
        pairs = []
        for v in vs:
            if not v['box']: continue
            un = [([a - m for a, m in zip(c, v['r'].moved)]) for c in (v['box'].lo, v['box'].hi)] if v['r'].moved else None
            for n, x in enumerate(lines): pairs.append((min(dist(x, v['box'].lo, v['box'].hi), dist(x, *un) if un else 1e9), dist(x, v['box'].lo, v['box'].hi), n, id(v), v))
        used, got = set(), set()
        for d, full, n, _, v in sorted(pairs, key=lambda p: p[:4]):
            if n in used or id(v) in got: continue
            used.add(n); got.add(id(v)); x = lines[n]
            if full <= 2: same += 1
            elif d <= 2: moved += 1; notes['The log\'s Core lacks the move over the level\'s buildings (000ee027), else the same'].append(v['name'])
            elif max(abs(p - q) for i in (0, 1) for p, q in zip(x[i][:2], (v['box'].lo, v['box'].hi)[i][:2])) <= 2: notes['The same place, another height (Core takes the foundation\'s own bounds, which the dump lacks)'].append('%s by %.0f' % (v['name'], full))
            elif v.get('plot') and v['plot'].actor[1] in b.dynamic: notes['The map put its plot elsewhere for that match'].append('%s at %s' % (v['name'], at(x[0])))
            else: out.append('%s: off by %.0f: log %s - %s (%s); tool %s - %s (%s)' % (v['name'], full, at(x[0]), at(x[1]), x[2].split(' (brush')[0][:140], at(v['box'].lo), at(v['box'].hi), (v['kind'] + ': ' + v['r'].src)[:140]))
        for v in left:
            if id(v) in got: continue
            if any(o is not v and o['name'] == v['name'] and id(o) in got for o in vs): notes['Another copy of its level is the one that match streamed'].append(v['name'])
            elif v['box'] and v.get('plot') and v['plot'].actor[1] in b.dynamic: notes['Not in the log: its plot wasn\'t streamed in that match'].append(v['name'])
            elif v['tags']: out.append('%s: no line in the log; the tool %s' % (v['name'], 'places it (%s)' % v['kind'] if v['box'] else 'has no place either'))
        out += ['the log places a volume this build\'s data lacks: %s at %s' % (k, at(x[0])) for n, x in enumerate(lines) if n not in used]
    total = sum(map(len, L.values()))
    return ['%d places in the log: %d the same, %d the same but for the move over their buildings; %d findings' % (total, same, moved, len(out))] + ['%s: %s' % (k, ', '.join(v)) for k, v in notes.items()] + out


def places_json(b, rows):
    P = {}
    for v in b.volumes:
        k = v['level'] + '/' + v['name']
        while k in P: k += "'"
        P[k] = dict(tags=v['tags'], events=v['events'], facing=v['facing'], bit=v['bit'], kind=v['kind'], src=v['r'].src, lo=v['box'].lo if v['box'] else None,
                              hi=v['box'].hi if v['box'] else None, verdict=v['verdict'][0], why=v['verdict'][1], loot=v.get('loot', 0), ownloot=v.get('ownloot'))
    return dict(build=b.name, volumes=P, tags={r['tag']: dict(verdict=r['verdict'], known=r['known'], challenges=r['challenges'], why=r['why']) for r in rows}, phoebe=b.phoebe,
                quest=[[q['tag'], list(q['p']), q['text'], q['events'], q['entry']] for q in b.quest], mask={str(k): len(v) for k, v in b.regions.items()})


def diff(new, old):
    out = []
    A, B = old['volumes'], new['volumes']
    for k in sorted(B.keys() - A.keys()): out.append('new volume %s (%s): %s, %s' % (k.split('/')[1], ', '.join(B[k]['tags']), B[k]['verdict'], B[k]['kind'] or 'no place'))
    for k in sorted(A.keys() - B.keys()): out.append('volume gone: %s (%s)' % (k.split('/')[1], ', '.join(A[k]['tags'])))
    for k in sorted(A.keys() & B.keys()):
        a, b, w = A[k], B[k], []
        if a['lo'] and b['lo']:
            m = max(abs(x - y) for x, y in zip(a['lo'] + a['hi'], b['lo'] + b['hi']))
            if m > 2: w.append('box moved or resized by %.0f' % m)
        for f in ('verdict', 'kind', 'facing', 'bit', 'events', 'tags', 'loot'):
            if a[f] != b[f]: w.append('%s %s -> %s' % (f, a[f] or 'none', b[f] or 'none'))
        if w: out.append('%s: %s' % (k.split('/')[1], '; '.join(w)))
    for k in sorted(new['tags'].keys() - old['tags'].keys()):
        if k not in {t for v in B.values() for t in v['tags']}: out.append('new tag %s: %s (%s)' % (k, new['tags'][k]['verdict'], ', '.join(new['tags'][k]['known'])))
    qa, qb = [json.dumps(x) for x in old['quest']], [json.dumps(x) for x in new['quest']]
    out += ['new quest location ' + x for x in qb if x not in qa] + ['quest location gone ' + x for x in qa if x not in qb]
    for k in sorted(new['phoebe'].keys() | old['phoebe'].keys()):
        if new['phoebe'].get(k) != old['phoebe'].get(k): out.append('Phoebe drop row %s: %s -> %s' % (k, old['phoebe'].get(k, 'none'), new['phoebe'].get(k, 'none')))
    for k in sorted(new['mask'].keys() | old['mask'].keys(), key=int):
        x, y = old['mask'].get(k, 0), new['mask'].get(k, 0)
        if x != y: out.append('discovery mask region %s: %d -> %d pixels' % (k, x, y))
    return out


def report(b, rows, now, prev, logcmp):
    T = collections.Counter(r['verdict'] for r in rows); V = collections.Counter(v['verdict'][0] for v in b.volumes)
    K = collections.Counter(v['kind'] or 'no source' for v in b.volumes)
    o = ['# Map locations of ' + b.name, '',
         'Tags: %d right, %d guessed, %d missing. Volumes: %d (%d right, %d guessed, %d missing).' % (T['right'], T['guessed'], T['missing'], len(b.volumes), V['right'], V['guessed'], V['missing']),
         'By source: ' + ', '.join('%d %s' % (n, k) for k, n in K.most_common()) + '.']
    o += ['Note: ' + n for n in b.notes]
    num = lambda v: '%s - %s' % (at(v['box'].lo), at(v['box'].hi)) if v['box'] else 'nowhere'
    def table(vs):
        r = ['| volume | tags | name | source | box | loot in it | why |', '|---|---|---|---|---|---|---|']
        for v in vs:
            r.append('| %s | %s | %s | %s | %s | %s | %s |' % (v['name'], ', '.join(v['tags']), v['facing'] + (' [' + ' '.join(v['events']) + ']' if v['events'] else ''), v['kind'] + ': ' + v['r'].src[:110] if v['box'] else '-', num(v), v.get('loot', '-'), v['verdict'][1][:260].replace('|', '/')))
        return r
    for w in ('missing', 'guessed'):
        vs = [v for v in b.volumes if v['verdict'][0] == w]
        if vs: o += ['', '## %s volumes (%d)' % (w.capitalize(), len(vs)), ''] + table(vs)
    ms = [r for r in rows if r['verdict'] == 'missing' and not r['volumes']]
    if ms: o += ['', '## Tags a challenge of this season needs that nothing on the map has (%d)' % len(ms), ''] + ['- %s: %s. Challenges: %s' % (r['tag'], r['why'], ', '.join(r['challenges'])) for r in ms]
    bad = []
    for v in b.volumes:
        mappoi = any(re.match(r'Athena\.Location\.(POI|UnnamedPOI)\.', t, re.I) for t in v['tags'])
        if mappoi and not v['facing'] and v['bit']: bad.append('%s has a map region but no name' % v['name'])
        if re.search(r'[<>]|placeholder|^todo', v['facing'], re.I): bad.append('%s is called "%s" on the map: %s' % (v['name'], v['facing'], 'Core-Backend sends "%s", a GUESS (the build does not hold the real text)' % b.texts[v['facing']] if v['facing'] in b.texts else 'MISSING, the real name has to come from Core-Backend\'s text hotfix'))
        if v['bit'] and b.mask and not b.regions.get(v['bit']): bad.append('%s: its map region %d is empty in the discovery mask' % (v['name'], v['bit']))
    bad += ['%s: %s, though the build itself says it stands there' % (v['name'], x) for v in b.volumes for x in v.get('epic', ())]
    bits = {v['bit'] for v in b.volumes}
    bad += ['map region %d (%d pixels) belongs to no volume' % (k, len(p)) for k, p in sorted(b.regions.items()) if k not in bits and k != 255 and len(p) >= 400]
    if bad: o += ['', '## Names and map regions', ''] + ['- ' + x for x in bad]
    for key, title in (('uncounted', 'Places whose discovery Core-Backend can not count'), ('unasked', 'Places without a discovery objective'), ('names', 'Names that differ'), ('backend', 'In Core-Backend, but not on the map')):
        if b.backend[key]: o += ['', '## %s (%d)' % (title, len(b.backend[key])), ''] + ['- ' + x for x in b.backend[key]]
    ph = {place_key(t): t for v in b.volumes for t in v['tags'] if place_key(t)}
    pl = {place_key(t) for v in b.volumes if v['box'] for t in v['tags']}
    x = ['%s (%s)' % (k, 'on' if n else 'off') for k, n in sorted(b.phoebe.items()) if k.lower() not in ph]
    y = sorted(t for k, t in ph.items() if '.POI.' in t and k not in {q.lower() for q in b.phoebe})
    on = [k for k, n in b.phoebe.items() if n and k.lower() in ph and k.lower() not in pl]
    if b.phoebe: o += ['', "## Phoebe's drop places", '', '%d rows, %d on. On but without a place: %s.' % (len(b.phoebe), sum(n > 0 for n in b.phoebe.values()), ', '.join(on) or 'none'), 'Rows no volume has a tag for: %s.' % (', '.join(x) or 'none'), 'Named places without a row (no bot drops there on purpose): %s.' % (', '.join(y) or 'none')]
    if b.dynamic:
        levels = b.level_files()
        o += ['', '## Plots that start off (%d)' % len(b.dynamic), '', 'The backend has to send the event, or the place is not on the map. A level in no readable pak can not load, whatever the backend sends.', '']
        for p in sorted((p for p in b.plots if p.actor[1] in b.dynamic), key=lambda p: (not b.switched.get(p.actor[1]), p.name)):
            ev = b.switched.get(p.actor[1])
            o.append('- %s at %s: %s%s' % (p.name, at(p.org), 'calendar event ' + ', '.join(ev) if ev else "by the map's Blueprints",
                                           '; **its level is in no readable pak**' if levels and p.name.lower() not in levels else ''))
    if logcmp: o += ['', '## Against the server log', ''] + ['- ' + l for l in logcmp]
    if prev is not None: o += ['', '## Changes since ' + prev[0] + ' (%d)' % len(prev[1]), ''] + (['- ' + l for l in prev[1][:400]] or ['- none'])
    need = [r for r in rows if r['challenges']]
    o += ['', '## This season\'s challenges by place (%d tags)' % len(need), '', '| tag | verdict | challenges |', '|---|---|---|'] + ['| %s | %s | %s |' % (r['tag'], r['verdict'], '; '.join('%s (%s)' % (q, now[r['tag']][q]) for q in r['challenges'][:4]) + (' and %d more' % (len(r['challenges']) - 4) if len(r['challenges']) > 4 else '')) for r in need]
    rv = [v for v in b.volumes if v['verdict'][0] == 'right']
    o += ['', '## Right volumes (%d)' % len(rv), ''] + table(rv)
    open(b.folder + '/report.md', 'w', encoding='utf-8').write('\n'.join(o) + '\n')
    with open(b.folder + '/locations.tsv', 'w', encoding='utf-8') as f:
        f.write('tag\tverdict\tknown by\tsources\tposition\tsize\tname\tloot\tchallenges\twhy\n')
        for r in rows:
            vs = [v for v in r['volumes'] if v['box']]
            f.write('\t'.join([r['tag'], r['verdict'], ','.join(r['known']), ' | '.join(sorted({v['kind'] for v in vs})), ' | '.join(at(v['box'].mid()) for v in vs[:8]), ' | '.join('%.0fx%.0fx%.0f' % tuple(2 * e for e in v['box'].ext()) for v in vs[:8]),
                               ' | '.join(dict.fromkeys(v['facing'] for v in vs if v['facing'])), str(sum(v.get('loot', 0) for v in vs)), ','.join(r['challenges']), r['why'].replace('\t', ' ')]) + '\n')
    print('\n'.join(o[2:4 + len(b.notes)]))
    for w in ('missing', 'guessed'):
        for v in b.volumes:
            if v['verdict'][0] == w: print('  %s: %s (%s)%s: %s' % (w, v['name'], ', '.join(v['tags']), ' by ' + v['kind'] if v['box'] else '', v['verdict'][1][:160]))
    for x in bad:
        if 'GUESS' in x or 'MISSING' in x: print('  name: ' + x)
    for l in o:
        if 'in no readable pak**' in l: print('  plot ' + l[2:].replace('**', ''))
    for r in ms: print('  missing: %s: %s; %s' % (r['tag'], r['why'], ', '.join(r['challenges'])))
    print('  against Core-Backend: ' + ', '.join('%d %s' % (len(b.backend[k]), t) for k, t in (('uncounted', 'discoveries it can not count'), ('unasked', 'places without a discovery'), ('names', 'names that differ'), ('backend', 'notes on what the map lacks'))))
    if logcmp: print('against the log:', logcmp[0])
    if prev is not None: print('changes since %s: %d' % (prev[0], len(prev[1])))
    print('report:', b.folder + '/report.md')


# ---------------------------------------------------------------- every build Core-Backend holds
PLACE = re.compile(r'Athena\.(?:Location|Quests\.Location)\.[A-Za-z0-9_.\-]*[A-Za-z0-9_]')
STAT_TEXT = ('sourceTags', 'targetTags', 'contextTags', 'condition')


def merge(old, new):
    """Core-Backend keeps a build's data as a JSON merge patch on Cert's (its src/gamedata/patch.js)."""
    if not isinstance(new, dict): return new
    out = dict(old) if isinstance(old, dict) else {}
    for k, v in new.items():
        if v is None: out.pop(k, None)
        else: out[k] = merge(out.get(k), v)
    return out


class Backend:
    """What Core-Backend holds of one build's places: the stat rows that name one, and the quests that ask for each row."""
    def __init__(s, folder, cl, base={}, path='', basepath=''):
        if basepath and os.path.exists(basepath): base = json.load(open(basepath, encoding='utf-8'))
        d = merge(base, json.load(open(path or '%s/gamedata/%s/athena.json' % (folder, cl), encoding='utf-8')))
        s.stats = {k.lower(): {t.rstrip('.') for t in PLACE.findall(' '.join(str(x.get(y) or '') for y in STAT_TEXT))} for k, x in (d.get('objectiveStats') or {}).items() if x}
        # A row with a type and nothing else: the game sends it by name, or Core-Backend's extractor found no such row in the table.
        s.empty = {k.lower() for k, x in (d.get('objectiveStats') or {}).items() if x and not any(x.get(y) for y in STAT_TEXT + ('templateId',))}
        s.asked, s.objectives = collections.defaultdict(set), {}
        for q, x in (d.get('quests') or {}).items():
            s.objectives[q.lower()] = {}
            for o in x.get('objectives') or []:
                s.objectives[q.lower()][o['name'].lower()] = (o.get('stat') or '').lower()
                if o.get('stat'): s.asked[o['stat'].lower()].add(q.lower())
        s.rows = collections.defaultdict(set)
        for k, ts in s.stats.items():
            for t in ts: s.rows[t.lower()].add(k)
        s.spelt = {t.lower(): t for ts in s.stats.values() for t in ts}


def plain(t): return re.sub(r'[^a-z0-9]', '', re.sub(r'^the ', '', (t or '').lower()))


def against_backend(b, path, now):
    """The map's places against Core-Backend's rows and quests, and their names against the quests' own text."""
    out = dict(uncounted=[], unasked=[], names=[], backend=[])
    # The names Core-Backend fills in for a pak's placeholders.
    fix = os.path.join(path, '..', '..', '..', 'src', 'services', 'fortnite', 'texthotfix.js') if path else ''
    b.texts = dict(re.findall(r'native: "(<[^"]+>)", text: "([^"]+)"', open(fix, encoding='utf-8').read())) if os.path.exists(fix) else {}
    base = os.path.join(os.path.dirname(os.path.dirname(path)), 'athena.json') if path else ''
    k = Backend('', '', {}, path, base) if path else None
    called = collections.defaultdict(set)
    for v in b.volumes:
        for t in v['tags']:
            if v['facing']: called[t.lower()].add(v['facing'])
        lands = [t for t in v['tags'] if re.match(r'Athena\.Location\.(POI|UnnamedPOI)\.', t, re.I)]
        if not lands: continue
        what = '%s "%s" (%s)' % (v['name'], v['facing'] or 'no name', ', '.join(lands))
        if not v['objective']:
            asks = sorted({q for t in lands for x in now if x.lower() == t.lower() for q in now[x]})
            out['unasked'].append(what + (': no discovery objective, challenges only: ' + ', '.join(asks) if asks else ': no discovery objective and no challenge of this season'))
        elif k:
            stat = k.objectives.get(v['quest'], {}).get(v['objective'])
            if stat is None: out['uncounted'].append('%s: %s has no objective %s' % (what, v['quest'], v['objective']))
            elif stat in k.empty or stat not in k.stats: out['uncounted'].append('%s: its row %s is not in the table' % (what, stat))
            elif not {t.lower() for t in k.stats[stat]} & {t.lower() for t in v['tags']}: out['uncounted'].append('%s: its row %s asks for %s' % (what, stat, ', '.join(sorted(k.stats[stat])) or 'no place'))
    for q in b.quest:
        if q['entry'] and q['text']: called[q['tag'].lower()].add(q['text'])
    for t, n in sorted(called.items()):
        if len({plain(x) for x in n}) > 1: out['names'].append('%s: the map calls it %s' % (t, ' and '.join('"%s"' % x for x in sorted(n))))
    by = collections.defaultdict(set)
    for t, qs in now.items():
        for q, ask in qs.items(): by[q, ask].add(t)
    for (q, ask), ts in sorted(by.items()):
        # Only a text that is about one named place says what that place is called.
        ts = {t for t in ts if called.get(t.lower()) and '.POI.' in t.upper()}
        if len(ts) == 1 and ask and not any(plain(n) in plain(ask) for n in called[next(iter(ts)).lower()]):
            t = next(iter(ts)); out['names'].append('%s: the map calls it "%s", %s says "%s"' % (t, '", "'.join(sorted(called[t.lower()])), q, ask))
    if k:
        have = {t.lower() for t in b.voltags} | {t.lower() for t in b.tagged} | {t.lower() for t in b.rows} | {q['tag'].lower() for q in b.quest}
        for q in sorted({v['quest'] for v in b.volumes if v['quest']}):
            used = {v['objective'] for v in b.volumes if v['quest'] == q}
            gone = sorted(o for o in k.objectives.get(q, {}) if o not in used and not any(t.lower() in have for t in k.stats.get(k.objectives[q][o], ())))
            if gone: out['backend'].append('%s: %d objectives have no place on this map any more: %s' % (q, len(gone), ', '.join(gone)))
    return out


def backend_builds(folder):
    names = dict(re.findall(r'(\d{7,8}): "([\d.]+)"', open(folder + '/src/builds/detect.js', encoding='utf-8').read()))
    base = folder + '/gamedata/athena.json'
    base = json.load(open(base, encoding='utf-8')) if os.path.exists(base) else {}
    return [(names.get(c, 'CL-' + c), Backend(folder, c, base)) for c in sorted((c for c in os.listdir(folder + '/gamedata') if c.isdigit() and os.path.exists('%s/gamedata/%s/athena.json' % (folder, c))), key=int)]


def runs(have, names):
    """[True, False, True, ...] as '3.0-3.6, 4.2'."""
    out, i = [], 0
    while i < len(have):
        if have[i]:
            j = i
            while j + 1 < len(have) and have[j + 1]: j += 1
            out.append(names[i] if i == j else names[i] + '-' + names[j]); i = j
        i += 1
    return out


def census(folder):
    """Compares the place lists of all builds in Core-Backend's gamedata with their neighbours."""
    B = backend_builds(folder)
    names = [n for n, _ in B]
    o = ['# Places in Core-Backend, build by build', '', '%d builds, %s to %s. A place is a location tag in a stat row, or a visit row.' % (len(B), names[0], names[-1])]
    def section(title, lines): o.extend(['', '## %s (%d)' % (title, len(lines)), ''] + (['- ' + l for l in lines] or ['- none']))
    tags = sorted({t for _, b in B for t in b.rows})
    spelt = {}
    for _, b in B: spelt.update(b.spelt)
    visits = sorted({k for _, b in B for k in b.stats if k.startswith('visit_')})
    gaps, gone, new = [], [], []
    for kind, keys, has in (('tag', tags, lambda b, k: k in b.rows), ('row', visits, lambda b, k: k in b.stats)):
        for k in keys:
            have = [has(b, k) for _, b in B]
            r = runs(have, names)
            last = len(have) - 1 - have[::-1].index(True)
            label = spelt.get(k, k)
            if len(r) > 1: gaps.append('%s: in %s' % (label, ', '.join(r)))
            if last < len(have) - 1: gone.append((last, label))
            new.append((have.index(True), label))
    section('In a build and a later one, but not between', gaps)
    at = collections.defaultdict(list)
    for i, k in gone: at[i].append(k)
    section('Last seen', ['%s, gone in %s: %s' % (names[i], names[i + 1], ', '.join(sorted(v))) for i, v in sorted(at.items())])
    at = collections.defaultdict(list)
    for i, k in new: at[i].append(k)
    section('First seen', ['%s: %s' % (names[i], ', '.join(sorted(v))) for i, v in sorted(at.items())])
    odd = collections.defaultdict(list)
    for i, (n, b) in enumerate(B):
        for q, os_ in b.objectives.items():
            for name, stat in os_.items():
                if stat.startswith('visit_') and stat not in b.stats: odd['%s asks for %s, which has no row' % (q, stat)].append(i)
    section('A quest asks for a visit row the build lacks', ['%s: %s' % (k, ', '.join(runs([i in v for i in range(len(B))], names))) for k, v in sorted(odd.items())])
    lone = collections.defaultdict(list)
    for i, (n, b) in enumerate(B):
        for k in b.empty:
            if k.startswith('visit_') and b.asked.get(k): lone['%s (%s)' % (k, ', '.join(sorted(b.asked[k])))].append(i)
    section('A visit row a quest asks for that names no place (Core counts any visit for it)', ['%s: %s' % (k, ', '.join(runs([i in v for i in range(len(B))], names))) for k, v in sorted(lone.items())])
    lone = collections.defaultdict(list)
    for i, (n, b) in enumerate(B):
        for k in b.stats:
            if k.startswith(('visit_location', 'visit_landmark')) and not b.asked.get(k): lone[k].append(i)
    section('A visit row no quest asks for', ['%s: %s' % (k, ', '.join(runs([i in v for i in range(len(B))], names))) for k, v in sorted(lone.items())])
    bare = collections.defaultdict(list)
    for i, (n, b) in enumerate(B):
        for t, rows in b.rows.items():
            if '.unnamedpoi.' in t and not any(b.asked.get(r) for r in rows): bare[t].append(i)
    section('A landmark tag no quest counts', ['%s: %s' % (spelt[k], ', '.join(runs([i in v for i in range(len(B))], names))) for k, v in sorted(bare.items())])
    forms = collections.defaultdict(lambda: collections.defaultdict(list))
    for i, (n, b) in enumerate(B):
        for ts in b.stats.values():
            for t in ts: forms[t.lower()][t].append(i)
    section('The same tag spelt in two ways (tags ignore case)', [' / '.join('%s (%s)' % (f, ', '.join(runs([i in v for i in range(len(B))], names))) for f, v in sorted(x.items())) for _, x in sorted(forms.items()) if len(x) > 1])
    out = ROOT + '/places.md'
    open(out, 'w', encoding='utf-8').write('\n'.join(o) + '\n')
    print('\n'.join(l for l in o if l.startswith(('## ', '%d builds' % len(B)))))
    print('report:', out)


def ver(n): return tuple(int(x) for x in re.findall(r'\d+', n))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('build', nargs='?'); p.add_argument('--census', metavar='CORE-BACKEND'); p.add_argument('paks', nargs='?'); p.add_argument('--cl', type=int); p.add_argument('--prev'); p.add_argument('--log'); p.add_argument('--athena'); p.add_argument('--all', action='store_true'); p.add_argument('--data'); p.add_argument('--engine', default='4.26')
    a = p.parse_args()
    if a.census: return census(a.census.replace('\\', '/').rstrip('/'))
    if not a.build: p.error('name a build, or --census')
    folder = ROOT + '/' + a.build
    os.makedirs(folder, exist_ok=True)
    info = json.load(open(folder + '/build.json')) if os.path.exists(folder + '/build.json') else {}
    cl = a.cl or info.get('cl') or next((int(m) for m in re.findall(r'CL-(\d{7,8})', a.paks or '')), None)
    if cl and cl != info.get('cl'): info['cl'] = cl; json.dump(info, open(folder + '/build.json', 'w'))
    done = [d for d in os.listdir(ROOT) if ver(d) and ver(d) < ver(a.build) and os.path.exists('%s/%s/places.json' % (ROOT, d))]
    prev = a.prev or (max(done, key=ver) if done else None)
    if a.paks: extract(folder, a.paks, prev, a.engine)
    if not os.path.exists(folder + '/world.tsv'): sys.exit('%s has not been read yet: give its pak folder too' % a.build)
    set_map(json.load(open(folder + '/build.json')).get('map') if os.path.exists(folder + '/build.json') else None)
    b = Build(a.build, folder)
    if ver(a.build) < (12, 50): b.notes.append('before 12.50 Core uses sources this tool has not: trust the names, tags and Core-Backend parts, not the places')
    Placer(b).run()
    for v in b.volumes: v['verdict'] = verdict(b, v)
    athena = find_athena(b, a.athena)
    now, old = challenges(b, athena)
    b.backend = against_backend(b, athena, now)
    rows = tag_rows(b, now, old, a.all)
    data = places_json(b, rows); json.dump(data, open(folder + '/places.json', 'w'))
    report(b, rows, now, (prev, diff(data, json.load(open('%s/%s/places.json' % (ROOT, prev))))) if prev else None, compare_log(b, a.log) if a.log else None)


if __name__ == '__main__':
    main()
