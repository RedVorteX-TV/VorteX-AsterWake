#!/usr/bin/env python3
# Asterwake's game window for the AppImage on GTK 4 and libadwaita (the system's python3-gobject), made for a handheld: it runs full screen in Steam's Game Mode
# and a controller drives it (SDL3, the AppImage's own libSDL3: d-pad or left stick moves, A chooses, B goes back, left / right change a setting). The
# Android launcher's game settings: resolution preset, frame rate cap, upscaler, vegetation, pipelines, the game profile's own options, the recommended
# settings for this device, the last log; and preparing a game, adding it (or this window) to Steam.
# AppRun starts it with NX_APPDIR, NX_SELF (the AppImage), NX_CONF (~/.config/asterwake), when the system has GTK 4 and libadwaita for python3.
#   launcher_gtk.py              the window
#   launcher_gtk.py --selftest   builds every page without a display loop and prints what it found (for tests)
# Play ends this window and starts the game in its place (exec), so a Steam shortcut of this window follows the game as its own process.
import os, re, sys, time, ctypes, shutil, signal, subprocess, tempfile, threading
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from launcher_core import *   # noqa: F401,F403 (APPDIR, SELF, CONF, games(), env_read, env_write, ...)
import launcher_core as core
import gi
gi.require_version('Gtk', '4.0'); gi.require_version('Adw', '1')
from gi.repository import Gtk, Adw, GLib, Gio, Gdk, Pango   # noqa: E402

try:
    gi.require_version('GLibUnix', '2.0'); from gi.repository import GLibUnix; _signal_add = GLibUnix.signal_add
except (ValueError, ImportError): _signal_add = GLib.unix_signal_add
GAME_MODE = bool(os.environ.get('SteamGameId') or os.environ.get('GAMESCOPE_WAYLAND_DISPLAY') or os.environ.get('XDG_CURRENT_DESKTOP', '').lower() == 'gamescope')
CSS = b"""
.aw-card { padding: 18px 22px; border-radius: 16px; }
.aw-name { font-size: 1.45em; font-weight: 700; }
.aw-ok { color: #3fb950; font-weight: 600; }
.aw-todo { color: #d29922; font-weight: 600; }
.aw-bad { color: #f85149; font-weight: 600; }
.aw-dim { opacity: 0.7; }
.aw-hint { font-size: 0.95em; opacity: 0.8; padding: 6px 12px; }
.aw-value { font-weight: 600; }
.aw-big button, button.aw-big { min-height: 44px; min-width: 150px; font-size: 1.05em; }
window.aw-gamemode { font-size: 1.15em; }
row:focus-visible, button:focus-visible { outline: 3px solid @accent_color; outline-offset: -3px; }
/* the controller's own mark: in Game Mode gamescope gives the window no keyboard focus, so GTK draws no focus ring at all (the focus moved unseen) */
row.aw-pad, button.aw-pad { outline: 3px solid @accent_color; outline-offset: -3px; background-color: alpha(@accent_color, 0.22); }
"""

# ---- choices of the settings page: (key, label, help, [(value or None for no line, text)], shown when (pack, game.tsv) → bool)
def _has(pack, key): return bool(tsv_rows(core.gtsv(pack), key)) if pack else True
PICTURE = [
    ('NX_FPS_CAP', 'Frame rate cap', 'The most frames a second the game runs at.', [(None, "The game's own"), ('30', '30 fps'), ('40', '40 fps'), ('45', '45 fps'), ('60', '60 fps')], None),
    ('DM_VK_PRESENT_SCALE', 'Upscaler', 'How the picture is scaled to the screen.',
     [(None, 'Default'), ('sgsr1', 'SGSR 1 (sharp)'), ('fsr1', 'FSR 1'), ('bicubic', 'Bicubic'), ('bilinear', 'Bilinear'), ('nearest', 'Nearest')], None),
    # (Banana Native 0.4.0's Game resolution, 0559314a: DM_WINDOW_SIZE for a game sized by its window getters (window_fn), its dynamic resolution's levels
    # (res_levels) or its render configurations (render_cfg): loader.c window_apply / res_levels, hle_render.c. Phone 900p is the new step between 1080p and 720p)
    ('DM_WINDOW_SIZE', 'Game resolution', "The size the game renders at. Lower is lighter on the GPU.",
     [(None, "Default (the game's own)"), ('1920x1080', '1080p'), ('1600x900', '900p'), ('1280x720', '720p'), ('960x540', '540p')],
     lambda p: _has(p, 'window_fn') or _has(p, 'res_levels') or _has(p, 'render_cfg')),
    ('DM_OPMODE', 'Console mode', 'How the game thinks it is played. Docked draws more.', [(None, 'Default (handheld)'), ('handheld', 'Handheld'), ('docked', 'Docked (TV)')], None),
    ('DM_VK_VEGETATION', 'Full vegetation', 'All the grass and leaves. Off is faster.', [(None, 'On'), ('0', 'Off')], lambda p: _has(p, 'mesh_vegetation_cut')),
    ('DM_VK_STRETCH', 'Stretch to screen', 'Fills the screen instead of keeping the picture shape.', [(None, 'Off'), ('1', 'On')], None),
    ('NX_OVERLAY', 'Performance overlay', 'fps, frame time and temperatures in a corner (MangoHud).', [(None, 'Off'), ('1', 'On')], None),
]
SPEED = [
    ('DM_VK_PSO_ASYNC', 'Background pipelines', 'New pipelines are made beside the game: fewer stalls, a draw may come a moment late.', [(None, 'Default (off)'), ('2', 'On'), ('0', 'Off')], None),
    ('DM_VK_PREDICT', 'Predict unseen pipelines', 'Makes pipelines the game is likely to need before it asks.', [(None, 'Off'), ('1', 'On')], None),
    ('DM_VK_INSTANCE', 'Instanced draws', 'Draws repeated objects in one go.', [(None, 'Default'), ('1', 'On'), ('0', 'Off')], None),
    ('DM_VK_CLASSIC_RP', 'Classic render passes', 'An older way of grouping draws (a fallback for drivers).', [(None, 'Default'), ('1', 'On'), ('0', 'Off')], None),
    ('NX_FP16', 'Fast FP16 shader math', 'Half precision where the driver allows it (Turnip). Faster, may show artefacts.', [(None, 'Off'), ('1', 'On')], None),
    ('DM_XBOX_LABELS', 'Xbox button labels', 'The game shows A/B/X/Y where a Switch has them swapped.', [(None, 'Off'), ('1', 'On')], None),
]
DEVICE = [
    ('DM_MEM_FILEBACK', 'RAM saver', "Keeps part of the game's data in a file instead of in memory.", [(None, 'Default (on)'), ('1', 'On'), ('0', 'Off')], None),
    ('DM_MEM_FILEBACK_KINDS', 'RAM saver moves', '', [(None, 'Default'), ('shader,texture', 'Shaders and textures'), ('shader', 'Shaders only')], None),
    ('NX_GOVERNOR', 'CPU speed policy', 'Needs the governor helper (README). "The system\'s own" leaves the power profile alone.',
     [(None, 'Default (schedutil)'), ('schedutil', 'Balanced (schedutil)'), ('performance', 'Always fastest'), ('0', "The system's own")], None),
    ('NX_GPU_SWAP', 'White-screen fix', "Keeps the GPU's memory out of swap while a game runs (Ocarina of Time's white 3D scene). Needs the GPU memory helper: Fix the white screen.",
     [(None, 'Default (on for Adreno 830)'), ('0', 'On'), ('1', 'Off')], None),
    ('NX_GPU_MAX', 'GPU always at full speed', 'The GPU stays at its top clock while the game runs: fewer sudden fps drops, more battery and heat. Put back when the game ends.',
     [(None, 'Off'), ('1', 'On (top clock)')], None),
    ('NX_FRAMEGEN', 'Frame generation', "Made-up frames between the game's (Lossless Scaling's Lossless.dll).", [(None, 'Off'), ('1', 'On')], None),
    ('NX_FRAMEGEN_MULT', 'Frames per game frame', '', [(None, '2x'), ('3', '3x'), ('4', '4x')], None),
]

# An exception in a GTK callback is only printed to stderr, which nobody sees from a menu entry or Steam: the window just does nothing (a player's
# Prepare: "Download" pressed, the packs folder made, no download). Every uncaught exception goes to launcher.log (llog, launcher_core) too, and the
# window's own callbacks (guard) show it
def _hook(t, v, tb, _old=sys.excepthook):
    log_exception(t, v, tb); _old(t, v, tb)
sys.excepthook = _hook

# ---- the controller: SDL3's gamepad events, read on the GTK main loop (no SDL window: SDL reads the pads by themselves)
class Pad:
    SOUTH, EAST, WEST, NORTH, BACK, GUIDE, START = 0, 1, 2, 3, 4, 5, 6
    LSHOULDER, RSHOULDER, UP, DOWN, LEFT, RIGHT = 9, 10, 11, 12, 13, 14
    EV_AXIS, EV_DOWN, EV_UP, EV_ADDED, EV_REMOVED = 0x650, 0x651, 0x652, 0x653, 0x654
    def __init__(self, on_button):
        self.on = on_button; self.sdl = None; self.held = {}; self.axes = {}; self.pads = {}
        os.environ.setdefault('SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD', '1')   # (Steam Input's pad, as AppRun sets it for the game)
        os.environ.setdefault('SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS', '1')
        for p in (os.path.join(APPDIR, 'usr/lib/sdl3/libSDL3.so.0'), 'libSDL3.so.0'):
            try: self.sdl = ctypes.CDLL(p); break
            except OSError: continue
        # NX_LAUNCHER_KEYS="<seconds>:<button>,..." (tests): buttons pressed at those times, as a pad would (names: the constants above, e.g. 2:DOWN,3:SOUTH)
        for step in filter(None, os.environ.get('NX_LAUNCHER_KEYS', '').split(',')):
            t, _, b = step.partition(':')
            if hasattr(self, b): GLib.timeout_add(int(float(t) * 1000), lambda b=b: (print('pad:', b, flush=True), self.on(getattr(self, b)), False)[2])
        llog('controller: SDL3 %s; %s' % ('loaded' if self.sdl else 'missing',
             ' '.join(f'{k}={v}' for k, v in sorted(os.environ.items()) if k.startswith(('SDL_', 'SteamGameId', 'SteamAppId', 'STEAM_COMPAT_APP', 'GAMESCOPE')))))
        self.logged = 0
        if not self.sdl: return
        self.sdl.SDL_Init.argtypes = [ctypes.c_uint32]; self.sdl.SDL_Init.restype = ctypes.c_bool
        self.sdl.SDL_PollEvent.argtypes = [ctypes.c_void_p]; self.sdl.SDL_PollEvent.restype = ctypes.c_bool
        self.sdl.SDL_OpenGamepad.argtypes = [ctypes.c_uint32]; self.sdl.SDL_OpenGamepad.restype = ctypes.c_void_p
        self.sdl.SDL_CloseGamepad.argtypes = [ctypes.c_void_p]
        self.sdl.SDL_GetError.restype = ctypes.c_char_p
        self.sdl.SDL_GetGamepadName.argtypes = [ctypes.c_void_p]; self.sdl.SDL_GetGamepadName.restype = ctypes.c_char_p
        for f in ('SDL_GetGamepadVendor', 'SDL_GetGamepadProduct'): getattr(self.sdl, f).argtypes = [ctypes.c_void_p]; getattr(self.sdl, f).restype = ctypes.c_uint16
        if not self.sdl.SDL_Init(0x2000): llog('controller: SDL_Init failed: %s' % self.sdl.SDL_GetError()); self.sdl = None; return   # SDL_INIT_GAMEPAD
        self.ev = ctypes.create_string_buffer(128)
        GLib.timeout_add(16, self.poll)

    def poll(self):   # (an exception must not end the GLib source: the controller would stop for good)
        try: self.poll1()
        except Exception as e:
            if self.logged < 40: self.logged += 1; llog(f'controller: {type(e).__name__}: {e}')
        return True

    def poll1(self):
        now = GLib.get_monotonic_time() / 1e6
        while self.sdl.SDL_PollEvent(self.ev):
            raw = self.ev.raw; t = int.from_bytes(raw[0:4], 'little'); which = int.from_bytes(raw[16:20], 'little')
            if t == self.EV_ADDED and which not in self.pads:
                p = self.pads[which] = self.sdl.SDL_OpenGamepad(which)
                llog('controller: pad %d %s' % (which, f"'{(self.sdl.SDL_GetGamepadName(p) or b'').decode(errors='replace')}' {self.sdl.SDL_GetGamepadVendor(p):04x}:{self.sdl.SDL_GetGamepadProduct(p):04x}" if p else 'not opened: %s' % self.sdl.SDL_GetError()))
            elif t == self.EV_REMOVED and which in self.pads: self.sdl.SDL_CloseGamepad(self.pads.pop(which))
            elif t == self.EV_DOWN:
                b = raw[20]; self.held[b] = now + 0.42
                if self.logged < 40: self.logged += 1; llog(f'controller: button {b} on pad {which}')
                self.on(b)
            elif t == self.EV_UP: self.held.pop(raw[20], None)
            elif t == self.EV_AXIS and raw[20] in (0, 1):   # the left stick as a d-pad
                v = int.from_bytes(raw[24:26], 'little', signed=True); a = raw[20]
                d = (self.DOWN if v > 0 else self.UP) if a == 1 else (self.RIGHT if v > 0 else self.LEFT)
                was = self.axes.get(a)
                if abs(v) > 20000 and was != d:
                    if was: self.held.pop(was, None)
                    self.axes[a] = d; self.held[d] = now + 0.42; self.on(d)
                elif abs(v) < 12000 and was: self.held.pop(was, None); self.axes[a] = None
        for b, at in list(self.held.items()):   # held direction: repeats
            if b in (self.UP, self.DOWN, self.LEFT, self.RIGHT) and now >= at: self.held[b] = now + 0.12; self.on(b)

# ---- a setting row: a value out of a list, changed with A / a click (next) or left / right
class CycleRow(Adw.ActionRow):
    def __init__(self, title, help_, choices, value, changed):
        super().__init__(title=title, subtitle=help_ or None, activatable=True)
        self.choices, self.changed = choices, changed
        vals = [c[0] for c in choices]
        if value is not None and value not in vals: choices.append((value, f'{value} (set in the file)'))
        self.i = [c[0] for c in choices].index(value) if value in [c[0] for c in choices] else 0
        box = Gtk.Box(spacing=6, valign=Gtk.Align.CENTER)
        box.append(Gtk.Label(label='◀', css_classes=['aw-dim']))
        self.lab = Gtk.Label(label=choices[self.i][1], css_classes=['aw-value'], width_chars=16)
        box.append(self.lab); box.append(Gtk.Label(label='▶', css_classes=['aw-dim']))
        self.add_suffix(box)
        self.connect('activated', lambda *_: self.step(1))
    def step(self, d):
        self.i = (self.i + d) % len(self.choices); self.lab.set_label(self.choices[self.i][1]); self.changed(self.choices[self.i][0])
    def set_value(self, v):
        vals = [c[0] for c in self.choices]
        if v in vals: self.i = vals.index(v); self.lab.set_label(self.choices[self.i][1])

class App(Adw.Application):
    def __init__(self):
        super().__init__(application_id='io.asterwake.Launcher', flags=Gio.ApplicationFlags.NON_UNIQUE)
        self.after = None; self.proc = None; self.busy = None; self.dialog = None; self.busy_e = None
        self.bar = self.step_lab = None; self.pulse = self.watchdog = None; self.update = None
        self.connect('activate', self.on_activate)
        for sig in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):   # (GLib's loop holds Python's handlers back: a kill by PID would wait for the next event)
            _signal_add(GLib.PRIORITY_HIGH, sig, lambda *_: (self.quit(), False)[1])

    # ---- window
    def on_activate(self, *_):
        prov = Gtk.CssProvider(); prov.load_from_data(CSS)
        Gtk.StyleContext.add_provider_for_display(Gdk.Display.get_default(), prov, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        Adw.StyleManager.get_default().set_color_scheme(Adw.ColorScheme.FORCE_DARK)
        self.win = Adw.ApplicationWindow(application=self, title='Asterwake', default_width=1180, default_height=760)
        if GAME_MODE: self.win.add_css_class('aw-gamemode'); self.win.fullscreen()
        self.nav = Adw.NavigationView(); self.win.set_content(self.nav)
        self.nav.add(self.home_page())
        self.win.present()
        self.marked = None; self.win.connect('notify::focus-widget', lambda *_: self.mark_focus())
        self.pad = Pad(self.on_pad)
        GLib.idle_add(self.focus_first)
        if os.environ.get('NX_LAUNCHER_OPEN') == 'profiles': GLib.timeout_add(500, lambda: (self.guard(self.open_profiles), False)[1])   # (tests)
        threading.Thread(target=lambda: (lambda u: GLib.idle_add(self.update_found, u) if u else None)(check_update()), daemon=True).start()
        # On an Adreno 830 the white-screen fix is on by default: offered at the first start while its helper is missing (once; the button stays)
        asked = os.path.join(CONF, '.gpumem-asked')
        if gpumem_needed() and adreno830() and env_read(os.path.join(CONF, 'settings.env')).get('NX_GPU_SWAP') != '1' and not os.path.exists(asked):
            try: os.makedirs(CONF, exist_ok=True); open(asked, 'w').close()
            except OSError: pass
            GLib.timeout_add(600, lambda: (self.fix_white(), False)[1])

    def toolbar(self, title, body, buttons=()):
        tv = Adw.ToolbarView(); hb = Adw.HeaderBar(title_widget=Adw.WindowTitle(title=title))
        for b in buttons: hb.pack_end(b)
        tv.add_top_bar(hb); tv.set_content(body)
        hint = Gtk.Label(label='Ⓐ choose   Ⓑ back   ◀ ▶ change a setting   ✚ menu: Start', css_classes=['aw-hint'], halign=Gtk.Align.START)
        tv.add_bottom_bar(hint)
        return tv

    def home_page(self):
        self.list = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=14, margin_top=12, margin_bottom=18, margin_start=24, margin_end=24)
        sc = Gtk.ScrolledWindow(vexpand=True, hscrollbar_policy=Gtk.PolicyType.NEVER); sc.set_child(self.list)
        btns = []
        for text, fn in (('Settings', lambda *_: self.open_settings(None, None, None)), ('Add Asterwake to Steam', lambda *_: self.steam_launcher()),
                         ('Add a game file', lambda *_: self.add_nup()), ('Game profiles', lambda *_: self.guard(self.open_profiles))):
            b = Gtk.Button(label=text); b.connect('clicked', fn); btns.append(b)
        if gpumem_needed():
            b = Gtk.Button(label='Fix the white screen'); b.connect('clicked', lambda *_: self.fix_white()); btns.append(b); self.fix_btn = b
        self.upd_btn = Gtk.Button(label='Update', css_classes=['suggested-action'], visible=False); self.upd_btn.connect('clicked', lambda *_: self.guard(self.offer_update))
        btns.append(self.upd_btn)
        if GAME_MODE: btns.append(self.button('Quit', lambda *_: self.quit()))
        self.refresh()
        return Adw.NavigationPage(title='Asterwake', tag='home', child=self.toolbar('Asterwake', sc, btns))

    def button(self, text, fn, kind=None):
        b = Gtk.Button(label=text, css_classes=['aw-big'] + ([kind] if kind else [])); b.connect('clicked', lambda *a: self.guard(fn, *a)); return b

    # ---- an exception in one of the window's own callbacks: logged with its traceback, a step stopped, the window usable again, and shown
    def guard(self, fn, *args):
        try: return fn(*args)
        except Exception as e: self.oops(e)

    def oops(self, e):
        log_exception(*sys.exc_info())
        if self.pulse: GLib.source_remove(self.pulse); self.pulse = None
        if self.watchdog: GLib.source_remove(self.watchdog); self.watchdog = None
        if self.proc:
            try: os.killpg(os.getpgid(self.proc.pid), signal.SIGTERM)
            except OSError: pass
        self.busy = None; self.proc = None; self.done_cb = None
        try: self.refresh()
        except Exception: log_exception(*sys.exc_info())
        self.tell(f'Something went wrong: {type(e).__name__}: {e}\n\nThe details are in {LLOG}.')

    def refresh(self):
        while (c := self.list.get_first_child()): self.list.remove(c)
        self.bar = self.step_lab = None   # (the busy card makes them again: never a widget of a card already gone)
        g = games(); hs = hosts(); self.in_steam = in_steam()
        if self.busy and self.busy not in g and self.busy_e: g[self.busy] = dict(self.busy_e)   # (the game being prepared always has its card)
        for i in sorted(g, key=lambda k: (k not in hs, g[k].get('name', k).lower())): self.list.append(self.card(i, g[i]))
        if not g: self.list.append(Gtk.Label(label='No games found. Put a game file (.nup) in ~/Games, or press “Add a game file”.', wrap=True))
        foot = Gtk.Label(label=f"This AppImage: {SRC.get('version', '?')} · games it can run: {len(hs)} · packs in {tilde(PACKS)}", css_classes=['aw-dim'], halign=Gtk.Align.START)
        self.list.append(foot)

    def card(self, i, e):
        st, text = core.state(i, e)
        c = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6, css_classes=['card', 'aw-card'])
        name = e.get('name', i)
        c.append(Gtk.Label(label=name, css_classes=['aw-name'], halign=Gtk.Align.START, wrap=True))
        c.append(Gtk.Label(label=text, css_classes=['aw-ok' if st == 'run' else 'aw-todo' if st in ('prepare', 'again') else 'aw-bad'], halign=Gtk.Align.START))
        det = [f'Title ID {i}', 'Pack: ' + (tilde(e['pack']) if e.get('pack') else 'none yet'), 'Game file: ' + (tilde(e['nup']) if e.get('nup') else 'not found')]
        if name + STEAM_SUFFIX in self.in_steam: det.append(f'In Steam as “{name + STEAM_SUFFIX}”')
        envp = os.path.join(CONF, i + '.env')
        if os.path.exists(envp) and env_read(envp): det.append('Own settings: ' + ', '.join(f'{k}={v}' for k, v in env_read(envp).items()))
        c.append(Gtk.Label(label=' · '.join(det[:3]) + ('\n' + '\n'.join(det[3:]) if det[3:] else ''), css_classes=['aw-dim'], halign=Gtk.Align.START, wrap=True,
                           wrap_mode=Pango.WrapMode.WORD_CHAR, xalign=0))
        row = Gtk.Box(spacing=10, margin_top=6)
        if self.busy == i:
            self.bar = Gtk.ProgressBar(show_text=True, hexpand=True, valign=Gtk.Align.CENTER); self.step_lab = Gtk.Label(label='Starting', css_classes=['aw-dim'])
            c.append(self.bar); c.append(self.step_lab); row.append(self.button('Stop preparing', lambda *_: self.stop()))
        elif st == 'nonup': row.append(self.button('Choose the game file', lambda *_: self.choose_nup(i)))
        elif st in ('prepare', 'again'): row.append(self.button('Prepare' if st == 'prepare' else 'Prepare again', lambda *_: self.prepare(e['nup']), 'suggested-action'))
        elif st == 'run':
            row.append(self.button('Play', lambda *_: self.play(e['pack']), 'suggested-action'))
        if st != 'nohost' and self.busy != i:
            row.append(self.button('Language: ' + self.lang_text(i), lambda *_: self.open_lang(i, name, e.get('pack'))))
            row.append(self.button('Game settings', lambda *_: self.open_settings(i, name, e.get('pack'))))
            if st == 'run':
                if name + STEAM_SUFFIX not in self.in_steam and steam_shortcut: row.append(self.button('Add to Steam', lambda *_: self.add_steam(i, name)))
                row.append(self.button('Last log', lambda *_: self.open_log(i, name)))
                row.append(self.button('Prepare again', lambda *_: self.prepare(e['nup']), 'flat'))
        if self.busy != i and any(shader_paths(i, e)):
            row.append(self.button('Delete shaders', lambda *_: self.open_shaders(i, name, e), 'flat'))
        if self.busy and self.busy != i:
            ch = row.get_first_child()
            while ch: ch.set_sensitive(False); ch = ch.get_next_sibling()
        c.append(row)
        return c

    def focus_first(self):
        def find(w):
            if isinstance(w, Gtk.Button) and w.has_css_class('suggested-action') and w.get_sensitive(): return w
            ch = w.get_first_child()
            while ch:
                r = find(ch)
                if r: return r
                ch = ch.get_next_sibling()
            return None
        b = find(self.list)
        if b: b.grab_focus()
        return False

    # ---- the controller
    def mark_focus(self):   # the focused button or row carries aw-pad (drawn whether or not the window has the keyboard focus)
        w = self.win.get_focus()
        while w and not isinstance(w, (Gtk.ListBoxRow, Gtk.Button)): w = w.get_parent()
        if w is self.marked: return
        if self.marked: self.marked.remove_css_class('aw-pad')
        self.marked = w
        if w: w.add_css_class('aw-pad')

    def on_pad(self, b):
        self.win.set_focus_visible(True)
        if self.pad.logged < 40:
            f = self.win.get_focus(); llog(f'controller: on_pad {b}: active={self.win.is_active()} focus={type(f).__name__ if f else None}')
        if not self.win.is_active() and not GAME_MODE and not os.environ.get('NX_LAUNCHER_KEYS'): return   # (desktop: only the window in front; scripted tests always)
        if os.environ.get('NX_LAUNCHER_KEYS'):   # (tests: what has the focus)
            f0 = self.win.get_focus(); t = f0
            while t and not isinstance(t, (Gtk.ListBoxRow, Gtk.Button)): t = t.get_parent()
            print('  focus:', type(t).__name__ if t else None, (t.get_title() if isinstance(t, Adw.PreferencesRow) else t.get_label() if isinstance(t, Gtk.Button) else ''), flush=True)
        P = Pad; d = {P.UP: Gtk.DirectionType.UP, P.DOWN: Gtk.DirectionType.DOWN, P.LEFT: Gtk.DirectionType.LEFT, P.RIGHT: Gtk.DirectionType.RIGHT}
        f = self.win.get_focus()
        if b in (P.LEFT, P.RIGHT):
            w = f
            while w and not isinstance(w, CycleRow): w = w.get_parent()
            if w: w.step(1 if b == P.RIGHT else -1); return
        if b in (P.UP, P.DOWN):
            if not f: self.focus_first(); return
            self.move(f, 1 if b == P.DOWN else -1)
        elif b in d:
            if not f: self.focus_first(); return
            self.win.child_focus(d[b])
        elif b == P.SOUTH and f:
            if isinstance(f, Adw.SwitchRow): f.set_active(not f.get_active())
            else: f.activate()
        elif b == P.EAST: self.back()
        elif b == P.START and self.nav.get_visible_page().get_tag() == 'home': self.focus_first()

    # Up / down: the next focusable widget of the page (or the open message) in tree order that lies on another line. GTK's own directional focus stops at
    # a row scrolled out of view, so a long settings page could not be walked with a controller; grab_focus scrolls the page to it
    def focusables(self):
        root = self.dialog or self.nav.get_visible_page(); out = []
        def walk(w):
            if not w.get_visible() or not w.get_sensitive() or (isinstance(w, Adw.HeaderBar) and not self.dialog): return   # (the header's back arrow: B)
            if w.get_focusable() and isinstance(w, (Gtk.Button, Gtk.ListBoxRow, Gtk.TextView)) and not (isinstance(w, Gtk.ListBoxRow) and not w.get_activatable() and not isinstance(w, Adw.PreferencesRow)):
                out.append(w)
                if isinstance(w, Gtk.ListBoxRow): return   # (a row's own buttons and switch go with it)
            c = w.get_first_child()
            while c: walk(c); c = c.get_next_sibling()
        walk(root); return out

    def move(self, f, step):
        ws = self.focusables()
        def y(w):
            ok, r = w.compute_bounds(self.win)
            return r.get_y() if ok else 0
        cur = f
        while cur and cur not in ws: cur = cur.get_parent()
        if cur is None: (ws[0] if ws else f).grab_focus(); return
        k, y0 = ws.index(cur), y(cur)
        for j in (range(k + 1, len(ws)) if step > 0 else range(k - 1, -1, -1)):
            if abs(y(ws[j]) - y0) > 4: ws[j].grab_focus(); return

    def back(self):
        if self.dialog: self.dialog.close(); return
        if self.nav.get_visible_page().get_tag() != 'home': self.nav.pop()

    # ---- messages (in the window: a controller reaches them)
    def ask(self, text, yes_text, then, no_text='Cancel'):
        if os.environ.get('NX_LAUNCHER_YES') == '1': self.guard(then); return
        dl = Adw.AlertDialog(heading='Asterwake', body=text); dl.add_response('no', no_text); dl.add_response('yes', yes_text)
        dl.set_response_appearance('yes', Adw.ResponseAppearance.SUGGESTED); dl.set_default_response('yes'); dl.set_close_response('no')
        def done(d, r):
            self.dialog = None
            if r == 'yes': self.guard(then)
        dl.connect('response', done); self.dialog = dl; dl.present(self.win)

    def tell(self, text):
        print('message: ' + text.replace('\n', ' | '), flush=True)
        if os.environ.get('NX_LAUNCHER_YES') == '1': return
        dl = Adw.AlertDialog(heading='Asterwake', body=text); dl.add_response('ok', 'OK')
        def done(*_): self.dialog = None
        dl.connect('response', done); self.dialog = dl; dl.present(self.win)

    # ---- the game's language, one tap from the card: a list of the languages the game ships (DM_LANG in <ID>.env; "Default" follows Settings, then the system's)
    def lang_text(self, i):
        v = env_read(os.path.join(CONF, i + '.env')).get('DM_LANG') or env_read(os.path.join(CONF, 'settings.env')).get('DM_LANG')
        return lang_name(v) if v else lang_name(system_lang() or 'en-US')

    def open_lang(self, i, name, pack):
        path = os.path.join(CONF, i + '.env'); cur = env_read(path).get('DM_LANG')
        every = env_read(os.path.join(CONF, 'settings.env')).get('DM_LANG'); sl = system_lang()
        langs = game_langs(pack)
        dflt = 'Default: ' + (f'{lang_name(every)} (Settings)' if every else f"the system's ({lang_name(sl)})" if sl else 'English (US)')
        g = Adw.PreferencesGroup(title='Game language', description='The language the game is shown in. Takes effect at the next start.')
        first = None
        for code, text in [(None, dflt)] + [(c, n) for c, n in LANG_CODES if not langs or c in langs]:
            r = Adw.ActionRow(title=text, activatable=True)
            if code == cur: r.add_suffix(Gtk.Label(label='✓', css_classes=['aw-ok'])); first = r
            def pick(_r, code=code):
                try: env_write(path, {'DM_LANG': code}, GAME_ENV_HEADER)
                except OSError as ex: self.tell(f'Could not save {tilde(path)}: {ex}'); return
                print(f'language: {i} DM_LANG={code or "(default)"}', flush=True)
                self.nav.pop(); self.refresh(); GLib.idle_add(self.focus_first)
            r.connect('activated', pick); g.add(r); first = first or r
        page = Adw.PreferencesPage(); page.add(g)
        title = f'{name}: language'
        self.nav.push(Adw.NavigationPage(title=title, tag='lang', child=self.toolbar(title, page)))
        GLib.idle_add(lambda: (first.grab_focus(), False)[1])

    # ---- the settings page (one game: <ID>.env; every game: settings.env)
    def open_settings(self, i, name, pack):
        path = os.path.join(CONF, (i or 'settings') + '.env'); cur = env_read(path)
        page = Adw.PreferencesPage()
        def setter(key):
            def f(v):
                try: env_write(path, {key: v}, GAME_ENV_HEADER if i else '')
                except OSError as ex: self.tell(f'Could not save {tilde(path)}: {ex}')
            return f
        rows = {}
        def group(title, items, desc=None):
            g = Adw.PreferencesGroup(title=title, description=desc); n = 0
            for key, label, help_, choices, shown in items:
                if shown and not shown(pack): continue
                r = CycleRow(label, help_, list(choices), cur.get(key), setter(key)); g.add(r); rows[key] = r; n += 1
            if n: page.add(g)
            return g
        if i and pack:
            pre = res_presets(pack)
            if pre: group('Resolution', [('NX_SCENE', 'Resolution', 'The size the game draws at. Performance is the fastest.', [(None, 'Default')] + pre, None)])
        sl = system_lang(); langs = game_langs(pack) if (i and pack) else []
        lc = [(c, n) for c, n in LANG_CODES if not langs or c in langs]
        group('Game', [('DM_LANG', 'Game language', 'The language the game is shown in. Takes effect at the next start.',
                        [(None, "System's language" + (f' ({lang_name(sl)})' if sl else ' (none: English)'))] + lc, None)])
        group('Picture', PICTURE); group('Speed', SPEED); group('Memory and device', DEVICE)
        if i and pack:
            opts = profile_options(pack)
            if opts:
                g = Adw.PreferencesGroup(title="This game's options", description='From the game profile. Most take effect at the next start.')
                # Rows of one key with different values (Elden Ring's DM_ER_TIMING: 60 FPS, 60 FPS capped at 40) are a choice: turning one on turns the others off
                same, busy = {}, [False]
                for o in opts:
                    v = cur.get(o['key']); on = v is not None and (v == o['value'] or (o['value'] == '1' and v not in ('0', '')))   # (a 0 of a 1-option is off)
                    sw = Adw.SwitchRow(title=o['label'], subtitle=o['help'] or None, active=on); sw.opt_value = o['value']
                    def flip(s, _p, o=o):
                        if busy[0]: return
                        setter(o['key'])(o['value'] if s.get_active() else None)
                        if s.get_active():
                            busy[0] = True
                            for w in same[o['key']]:
                                if w is not s: w.set_active(False)
                            busy[0] = False
                    sw.connect('notify::active', flip); g.add(sw); same.setdefault(o['key'], []).append(sw)
                    if o['key'] not in rows: rows[o['key']] = sw
                rows['.same'] = same
                page.add(g)
            rec = Adw.PreferencesGroup(title='Recommended', description=self.rec_text(pack))
            b = Adw.ButtonRow(title='Use the recommended settings for this device'); b.connect('activated', lambda *_: self.apply_rec(path, pack, rows, i)); rec.add(b)
            page.add(rec)
        info = Adw.PreferencesGroup(description=f'Saved as you change them, in {tilde(path)}. ' + ('“Default” follows Settings (every game).' if i else 'A game can change them in its own settings.'))
        page.add(info)
        title = f'{name}: settings' if i else 'Settings for every game'
        self.nav.push(Adw.NavigationPage(title=title, tag='settings', child=self.toolbar(title, page)))
        GLib.idle_add(lambda: (page.child_focus(Gtk.DirectionType.TAB_FORWARD), False)[1])

    def rec_text(self, pack):
        dev = core.device(); self.dev = dev
        r = recommended(pack, dev)
        what = ', '.join(f'{k}={v}' if v is not None else f'no {k}' for k, v in r.items()) or 'nothing'
        return f"This device: {dev.get('name', 'unknown GPU')}. The game profile recommends: {what}."

    def apply_rec(self, path, pack, rows, i):
        r = recommended(pack, getattr(self, 'dev', None))
        try: env_write(path, r, GAME_ENV_HEADER)
        except OSError as ex: self.tell(f'Could not save {tilde(path)}: {ex}'); return
        same = rows.get('.same', {})
        for k, v in r.items():
            w = rows.get(k)
            if k in same and len(same[k]) > 1:
                for s in same[k]: s.set_active(v is not None and v == s.opt_value)
            elif isinstance(w, CycleRow): w.set_value(v)
            elif isinstance(w, Adw.SwitchRow): w.set_active(v is not None)
        self.tell('The recommended settings are on: ' + (', '.join(f'{k}={v}' for k, v in r.items() if v is not None) or 'the defaults'))

    # ---- one game's shaders: the cache playing builds, or the whole prepared pack (its saves, settings and logs stay)
    def open_shaders(self, i, name, e):
        cache, pack = shader_paths(i, e)
        page = Adw.PreferencesPage()
        g = Adw.PreferencesGroup(title='Shaders', description=f'{name} ({i}). Your saves, settings and logs are kept.')
        first = None
        if cache:
            b = Adw.ButtonRow(title=f'Delete the shader cache ({human(du(cache))})')
            b.connect('activated', lambda *_: self.del_shaders(i, name, cache, 'the shader cache',
                      'It is built again as you play: the next start and new areas take longer at first.'))
            g.add(b); first = b
            g.add(Adw.ActionRow(title='Shader cache', subtitle='Compiled pipelines and the internal copy of the shader library. Use it after a driver update or when the picture looks wrong.'))
        if pack:
            b = Adw.ButtonRow(title=f'Delete the prepared pack and its shaders ({human(du(pack))})')
            b.add_css_class('destructive-action')
            b.connect('activated', lambda *_: self.del_shaders(i, name, cache + pack, 'the prepared pack, its shader library and the shader cache',
                      'To play again the game has to be prepared again (an hour or more).'))
            g.add(b); first = first or b
            g.add(Adw.ActionRow(title='Prepared pack', subtitle=tilde(pack[0])))
        if not first: g.add(Adw.ActionRow(title='Nothing to delete'))
        page.add(g)
        title = f'{name}: shaders'
        self.nav.push(Adw.NavigationPage(title=title, tag='shaders', child=self.toolbar(title, page)))
        if first: GLib.idle_add(lambda: (first.grab_focus(), False)[1])

    def del_shaders(self, i, name, paths, what, after):
        if game_running(): self.tell('A game is running: close it first.'); return
        def go():
            if game_running(): self.tell('A game is running: close it first.'); return
            bad = delete_paths(paths)
            print(f'shaders: {i} deleted {what}' + (f' (failed: {bad})' if bad else ''), flush=True)
            self.nav.pop(); self.refresh(); GLib.idle_add(self.focus_first)
            self.tell(f'Could not delete:\n' + '\n'.join(tilde(p) for p in bad) if bad else f'Deleted {what} of {name}.')
        self.ask(f'Delete {what} of {name}?\n\n{after}\nYour saves and settings are kept.', 'Delete', go)

    # ---- game profiles: the ones this version's release offers (profiles.tsv), downloaded into the packer's profiles folder for Prepare. Prepare fetches the
    # profile of the game it prepares by itself; here the player can fetch others ahead (offline later) or delete them. Switch 1 profiles are hidden behind
    # a switch: this AppImage runs no Switch 1 game (Peanuts Native does)
    def open_profiles(self):
        page = Adw.PreferencesPage(); self.prof_page = page; self.prof_show1 = getattr(self, 'prof_show1', False)
        g = Adw.PreferencesGroup(title='Game profiles', description='Reading the list of this version…'); page.add(g); self.prof_groups = [g]
        self.nav.push(Adw.NavigationPage(title='Game profiles', tag='profiles', child=self.toolbar('Game profiles', page)))
        def load():
            lst = core.profile_list()
            GLib.idle_add(lambda: (self.guard(self.fill_profiles, lst), False)[1])
        threading.Thread(target=load, daemon=True).start()

    def fill_profiles(self, lst):
        page = getattr(self, 'prof_page', None)
        if not page: return
        for grp in list(getattr(self, 'prof_groups', [])):
            try: page.remove(grp)
            except Exception: pass
        self.prof_groups = []
        if lst is None:
            g = Adw.PreferencesGroup(title='Game profiles', description="This version's release has no separate profiles (or there is no network): Prepare downloads "
                                     "the whole source with every Switch 2 profile, as before.")
            page.add(g); self.prof_groups.append(g); return
        here = sum(1 for p in lst if p['here'])
        top = Adw.PreferencesGroup(title='Game profiles', description=f'A profile is what Prepare needs to know about one game. Prepare downloads the one it needs by '
                                   f'itself; download others here to prepare them later without network. {here} downloaded.')
        sw = Adw.SwitchRow(title='Show Switch 1 profiles', subtitle='Asterwake runs Switch 2 games. For Switch 1, Peanuts Native is recommended.', active=self.prof_show1)
        sw.connect('notify::active', lambda r, _p: (setattr(self, 'prof_show1', r.get_active()), self.guard(self.fill_profiles, lst)))
        top.add(sw); page.add(top); self.prof_groups.append(top)
        hs = hosts()
        for sw_n, title in (('2', 'Switch 2'), ('1', 'Switch 1')):
            if sw_n == '1' and not self.prof_show1: continue
            g = Adw.PreferencesGroup(title=title)
            for p in sorted((p for p in lst if p['switch'] == sw_n), key=lambda p: (not p['here'], p['name'].lower())):
                sub = f"{p['id']} · {human(p['bytes'])}" + (f" · {p['readiness']}" if p['readiness'] not in ('', '-') else '')
                if p['id'] not in hs: sub += ' · this AppImage cannot run it'
                r = Adw.ActionRow(title=p['name'], subtitle=sub)
                b = Gtk.Button(label='Delete' if p['here'] else 'Download', valign=Gtk.Align.CENTER, css_classes=['destructive-action' if p['here'] else 'suggested-action'])
                b.connect('clicked', lambda btn, p=p: self.guard(self.profile_action, p, btn, lst))
                r.add_suffix(b); r.set_activatable_widget(b); g.add(r)
                if p['id'] == getattr(self, 'prof_focus', None): GLib.idle_add(lambda r=r: (r.grab_focus(), False)[1])   # (the pad stays on the row just changed)
            page.add(g); self.prof_groups.append(g)

    def profile_action(self, p, btn, lst):
        if self.busy: self.tell('A game is being prepared: wait until it ends.'); return
        remove = p['here']; self.prof_focus = p['id']
        btn.set_sensitive(False); btn.set_label('Deleting…' if remove else 'Downloading…')
        def run():
            r = subprocess.run(['sh', '-c', core.profile_script(p['id'], remove)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=core.step_env())
            llog(f"profiles: {'delete' if remove else 'download'} {p['id']}: exit {r.returncode} {r.stdout.strip()[-300:]}")
            def done():
                if r.returncode == 0: p['here'] = not remove
                else: self.tell(f"{'Deleting' if remove else 'Downloading'} the profile of {p['name']} failed:\n\n" + r.stdout.strip()[-600:])
                self.fill_profiles(lst)
            GLib.idle_add(lambda: (self.guard(done), False)[1])
        threading.Thread(target=run, daemon=True).start()

    # ---- the last log
    def open_log(self, i, name):
        f = last_log(i)
        try: lines = open(f, errors='replace').read().splitlines()[-400:] if f else ['No log yet: play the game once.']
        except OSError as ex: lines = [str(ex)]
        tv = Gtk.TextView(editable=False, monospace=True, wrap_mode=Gtk.WrapMode.WORD_CHAR, focusable=True, cursor_visible=False,
                          left_margin=12, right_margin=12, top_margin=8, bottom_margin=8)
        tv.get_buffer().set_text('\n'.join(lines))
        sc = Gtk.ScrolledWindow(vexpand=True); sc.set_child(tv)
        def end():
            adj = sc.get_vadjustment(); adj.set_value(adj.get_upper()); return False
        GLib.timeout_add(150, end)
        title = f'{name}: last log' + (f' ({os.path.basename(f)})' if f else '')
        self.nav.push(Adw.NavigationPage(title=title, tag='log', child=self.toolbar(title, sc)))

    # ---- actions
    def play(self, pack):
        if subprocess.run(['pgrep', '-f', '[u]sr/bin/nxhost_'], stdout=subprocess.DEVNULL).returncode == 0:
            self.tell('A game is already running.'); return
        first_settings(pack, getattr(self, 'dev', None))
        self.after = [SELF, pack]; self.quit()

    def choose_nup(self, i):
        fd = Gtk.FileDialog(title='The game file (.nup)'); flt = Gtk.FileFilter(); flt.add_pattern('*.nup'); flt.set_name('Game file (.nup)')
        fs = Gio.ListStore.new(Gtk.FileFilter); fs.append(flt); fd.set_filters(fs); fd.set_initial_folder(Gio.File.new_for_path(GAMES))
        def done(d, r):
            try: f = d.open_finish(r).get_path()
            except GLib.Error: return
            if i is None:
                n = nup_title_id(f)
                if not n: self.tell('Cannot read its title ID: not a game file (.nup) with a base or an update.'); return
            else: n = i
            os.makedirs(CONF, exist_ok=True); open(os.path.join(CONF, n + '.nup'), 'w').write(f + '\n'); self.refresh()
            if i is None and n in hosts(): self.ask('Prepare it now? (15-40 minutes)', 'Prepare', lambda: self.prepare(f))
        fd.open(self.win, None, done)

    def add_nup(self): self.choose_nup(None)

    def steam_run(self, args, what, close=False):
        r = subprocess.run([SELF] + args[:1] + (['--close-steam'] if close else []) + args[1:], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        out = r.stdout.strip()
        if r.returncode == 3 and not close:
            self.ask(f'Steam has to close for a moment to add {what} (it starts again by itself). Close Steam now?', 'Close Steam', lambda: self.steam_run(args, what, True)); return
        if r.returncode == 4: self.tell(f'{what} can only be added to Steam from Desktop Mode (Steam cannot be closed from inside Game Mode).'); return
        self.tell((f'{what} is in Steam now: in Game Mode, Library, Non-Steam.' if r.returncode == 0 else f'{what} was not added to Steam.') + (f'\n\n{out}' if out else ''))
        self.refresh()

    # ---- the white-screen fix (linux/appimage/install-gpumem-helper.sh through pkexec, once): while a game runs the msm GPU driver keeps GPU buffers out of swap
    def fix_white(self):
        def go():
            # The AppImage's files are a FUSE mount only this user can read (no allow_other): root, under pkexec, cannot open them. So the
            # installer and the helper are copied to a folder of their own first, and pkexec runs the copy
            src = os.path.join(APPDIR, 'usr/share/asterwake')
            try:
                tmp = tempfile.mkdtemp(prefix='asterwake-fix-'); os.chmod(tmp, 0o755)
                for f in ('install-gpumem-helper.sh', 'asterwake-gpumem'): shutil.copy(os.path.join(src, f), tmp); os.chmod(os.path.join(tmp, f), 0o755)
                inst = os.path.join(tmp, 'install-gpumem-helper.sh')
            except OSError as e: self.tell(f'The fix could not be prepared ({e}).'); return
            try: p = subprocess.Popen(['pkexec', 'sh', inst, os.environ.get('USER') or os.getlogin()], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            except OSError as e: self.tell(f'pkexec could not start ({e}). In a terminal: sudo sh {inst} $USER'); return
            def wait():
                if p.poll() is None: return True
                out = p.stdout.read().strip()
                inst_shown = inst   # (kept on failure: the AppImage's own copy cannot be run by sudo either)
                if p.returncode == 0 and not gpumem_needed():
                    shutil.rmtree(tmp, ignore_errors=True)
                    self.tell('Done. From now on, while an Asterwake game runs, the GPU\'s memory stays out of swap; other games are not affected.')
                    if getattr(self, 'fix_btn', None): self.fix_btn.set_visible(False)
                else:
                    self.tell('The fix was not installed' + (' (the password was not given).' if p.returncode in (126, 127) else '.') +
                              (' In Game Mode the password window may not show: try from Desktop Mode.' if GAME_MODE else '') + f'\n\nIn a terminal: sudo sh {inst_shown} $USER' + (f'\n\n{out}' if out else ''))
                return False
            GLib.timeout_add(300, wait)
        self.ask('Some runs of Ocarina of Time show a white 3D scene: the kernel’s GPU driver swaps GPU memory out and the GPU then reads stale data. '
                 'The fix keeps the GPU’s memory out of swap, only while an Asterwake game runs. It is installed once and asks for your password (administrator). Install it now?',
                 'Install', go)

    def add_steam(self, i, name): self.steam_run(['--steam', i], name)
    def steam_launcher(self): self.steam_run(['--steam-launcher'], 'Asterwake (this window)')

    # ---- preparing (launcher.py's steps: the pack tools once, then linux-pack.sh into <pack>.new, renamed when it is whole)
    def prepare(self, nup):
        i = nup_title_id(nup)
        if not i: self.tell('Cannot read the title ID of this game file.'); return
        if subprocess.run(['pgrep', '-f', '[u]sr/bin/nxhost_'], stdout=subprocess.DEVNULL).returncode == 0: self.tell('A game is running. Close it first: preparing needs the memory.'); return
        for tool in ('spirv-val', 'curl'):
            if not shutil.which(tool): self.tell(f'{tool} is missing (spirv-val: the spirv-tools package).'); return
        if 'commit' not in SRC: self.tell('This AppImage does not say which source it was built from: it cannot prepare.'); return
        self.out = os.path.join(PACKS, i)
        tools, pack, _ = prepare_scripts(nup, self.out)
        def go():
            self.busy = i; self.busy_e = {'name': nup_name(nup), 'nup': nup}
            self.log = os.path.join(PE, f'prepare-{i}.log'); os.makedirs(PE, exist_ok=True); os.makedirs(PACKS, exist_ok=True)
            llog(f'prepare: {i} from {nup}' + (' (the pack tools first)' if tools else ''))
            self.refresh(); self.pack_script = pack
            if not self.bar: raise RuntimeError(f'no card to show the progress of {i} on')
            if tools:
                self.step_lab.set_label('Downloading the pack tools (about 10 minutes, once)…')
                self.pulse = GLib.timeout_add(300, lambda: (self.bar.pulse() if self.bar else None, True)[1])
                self.start(tools, self.tools_done, 'pack tools', [PE])
            else: self.run_pack()
        if tools: self.ask('Preparing needs the pack tools of this Asterwake version, once: the packer (about 20 MB, or 130 MB when this version\'s release has no separate tools), Python packages and the .NET 10 runtime, then this game\'s profile. About 10 minutes. Download them now?', 'Download', go)
        else: self.guard(go)

    def start(self, script, done, what, watch):
        inh, note = inhibitor()   # (tried first: a systemd-inhibit that hangs would hold the step before its first command)
        self.logf = open(self.log, 'w')
        if note: self.logf.write('note: ' + note + '\n'); self.logf.flush()
        self.proc = subprocess.Popen(inh + ['sh', '-c', script], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, start_new_session=True, env=step_env())
        llog(f'start: {what}: {" ".join(inh + ["sh", "-c"])} <{len(script)} bytes>, pid {self.proc.pid}, log {self.log}')
        self.done_cb = done; self.partial = b''; self.what = what
        # no output and nothing written for QUIET_S seconds: the player is asked (stop or keep waiting) instead of a bar that pulses for ever
        self.watch = watch; self.last_act = time.monotonic(); self.act_size = None; self.quiet = QUIET_S
        if self.watchdog: GLib.source_remove(self.watchdog)
        self.watchdog = GLib.timeout_add_seconds(min(15, max(1, QUIET_S // 4)), lambda: self.guard(self.check_quiet) or False)
        GLib.io_add_watch(self.proc.stdout, GLib.PRIORITY_DEFAULT, GLib.IOCondition.IN | GLib.IOCondition.HUP, lambda *a: bool(self.guard(self.output, *a)))

    def check_quiet(self):
        if not self.proc: self.watchdog = None; return False
        now = time.monotonic()
        if now - self.last_act < min(30, self.quiet / 2): return True
        size = tree_size(self.watch)
        if size != self.act_size:
            if self.act_size is not None: self.last_act = now
            self.act_size = size
        quiet = int(now - self.last_act)
        if quiet >= self.quiet and not self.dialog:
            llog(f'quiet: {self.what}: no output and nothing written for {quiet} s (pid {self.proc.pid})')
            self.quiet = min(self.quiet * 2, 900); self.last_act = now
            self.ask(quiet_text(quiet, self.log), 'Stop preparing', self.stop_now, 'Keep waiting')
        return True

    def output(self, src, cond):
        data = os.read(self.proc.stdout.fileno(), 65536) if self.proc else b''
        if data:
            self.last_act = time.monotonic()
            self.partial += data; *lines, self.partial = self.partial.split(b'\n')
            for l in (x.decode('utf-8', 'replace') for x in lines):
                self.logf.write(l + '\n')
                m = re.match(r'progress (\d+) (\d+)', l)
                if m and int(m.group(2)):
                    if not self.bar: continue
                    a, b = int(m.group(1)), int(m.group(2)); self.bar.set_fraction((5 + 90 * a // b) / 100); self.step_lab.set_label(f'Shaders: {a} of {b}')
                elif not self.bar: continue
                elif (m := re.match(r'progress: (\d+)/(\d+)', l)) and int(m.group(2)):   # the split's file scan (shader_split.py): only the label moves, the stage is not the shader count
                    self.step_lab.set_label(f'{getattr(self, "stage_lab", "Reading the game files")}: {int(m.group(1)):,} of {int(m.group(2)):,}')
                elif 'rewriting' in l: self.bar.set_fraction(0.02); self.step_lab.set_label('Rewriting the game code…')
                elif l.startswith('stage: '): self.stage_lab = l[7:]; self.step_lab.set_label(l[7:])
                elif 'linux-pack' in l or 'translator' in l or 'ready:' in l: self.step_lab.set_label(l[:100])
            self.logf.flush(); return True
        rc = self.proc.wait() if self.proc else 1; self.logf.close(); llog(f'finished: {getattr(self, "what", "?")}: exit {rc}')
        if self.watchdog: GLib.source_remove(self.watchdog); self.watchdog = None
        if self.pulse: GLib.source_remove(self.pulse); self.pulse = None
        cb = self.done_cb; self.done_cb = None
        if cb: cb(rc == 0)
        return False

    def tools_done(self, ok):
        if not ok: return self.failed('Getting the pack tools failed.')
        self.run_pack()

    def run_pack(self):
        shutil.rmtree(self.out + '.new', ignore_errors=True); self.bar.set_fraction(0.01); self.step_lab.set_label('Reading the game file…')
        self.start(self.pack_script, self.pack_done, 'prepare', [self.out + '.new', self.out + '-work'])

    def pack_done(self, ok):
        if not ok or not os.path.isfile(os.path.join(self.out + '.new', 'pack.tsv')):
            shutil.rmtree(self.out + '.new', ignore_errors=True); return self.failed('Preparing failed.')
        shutil.rmtree(self.out + '.old', ignore_errors=True)
        if os.path.isdir(self.out): os.rename(self.out, self.out + '.old')
        os.rename(self.out + '.new', self.out); shutil.rmtree(self.out + '.old', ignore_errors=True)
        subprocess.run([SELF, '--install'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        first_settings(self.out, getattr(self, 'dev', None))
        name = tsv(os.path.join(self.out, 'pack.tsv')).get('name', self.busy); i = self.busy
        self.busy = None; self.proc = None; self.refresh(); print(f'prepared: {name}', flush=True)
        if steam_shortcut and name + STEAM_SUFFIX not in in_steam(): self.ask(f'{name} is ready to play.\n\nAdd it to Steam too, to play it from Game Mode?', 'Add to Steam', lambda: self.add_steam(i, name), 'Not now')
        else: self.tell(f'{name} is ready to play.')

    def failed(self, what):
        try: tail = [l for l in open(self.log, errors='replace').read().splitlines() if not l.startswith('progress')][-8:]
        except OSError: tail = []
        self.busy = None; self.proc = None; self.refresh(); print('failed: ' + what, flush=True)
        self.tell(what + f'\n\nThe last lines of its log ({tilde(self.log)}):\n\n' + '\n'.join(tail))

    def stop(self): self.ask('Stop preparing? The game keeps its current pack.', 'Stop', self.stop_now)

    def stop_now(self):
        if not self.proc: return
        self.done_cb = None; llog(f'stopped: {getattr(self, "what", "?")} (pid {self.proc.pid})')
        if self.watchdog: GLib.source_remove(self.watchdog); self.watchdog = None
        if self.pulse: GLib.source_remove(self.pulse); self.pulse = None
        try: os.killpg(os.getpgid(self.proc.pid), signal.SIGTERM)
        except OSError: self.proc.kill()
        if getattr(self, 'updating', False): self.updating = False; self.proc = None; self.upd_btn.set_sensitive(True); self.upd_btn.set_label(f'Update to {self.update["version"]}'); return
        shutil.rmtree(self.out + '.new', ignore_errors=True); self.busy = None; self.proc = None; self.refresh()

    # ---- updates (launcher_core.check_update: the newest release of the fork this AppImage comes from), checked in the background at each start
    def update_found(self, u):
        self.update = u; self.upd_btn.set_label(f'Update to {u["version"]}'); self.upd_btn.set_visible(True)
        return False

    def offer_update(self):
        u = self.update
        if not u: return
        if self.proc: self.tell('Wait until preparing ends.'); return
        notes = u['notes'][:600] + ('…' if len(u['notes']) > 600 else '')
        if not can_self_update():
            self.tell(f'Asterwake {u["version"]} is out.\n\n{notes}\n\nDownload it from {u["page"]}'); return
        self.ask(f'Asterwake {u["version"]} is out (this is {SRC.get("release")}).\n\n{notes}\n\nDownload it now? It replaces {tilde(SELF)}; '
                 'your games, packs, saves and settings are kept.', 'Update', self.do_update)

    def do_update(self):
        u = self.update; self.updating = True; self.upd_btn.set_sensitive(False); self.upd_btn.set_label('Downloading the update…')
        self.log = os.path.join(PE, 'update.log'); os.makedirs(PE, exist_ok=True)
        self.start(update_script(u), self.update_done, 'update ' + u['tag'], [SELF + '.new'])

    def update_done(self, ok):
        self.updating = False; self.proc = None
        if not ok:
            self.upd_btn.set_sensitive(True); self.upd_btn.set_label(f'Update to {self.update["version"]}')
            try: tail = open(self.log, errors='replace').read().splitlines()[-6:]
            except OSError: tail = []
            self.tell('The update was not installed.\n\n' + '\n'.join(tail)); return
        self.upd_btn.set_visible(False)
        self.ask(f'Asterwake {self.update["version"]} is installed. Start it now?', 'Restart', lambda: (setattr(self, 'after', [SELF]), self.quit()), 'Later')

def selftest():
    """Every page built and torn down without a main loop: what the window would show (NX_LAUNCHER_YES answers yes)"""
    g = games(); print('games:', len(g)); dev = core.device(); print('device:', dev)
    for i, e in sorted(g.items()):
        st = core.state(i, e); line = f'{i} {e.get("name")}: {st[0]}'
        c, pk = shader_paths(i, e); line += f' | shaders: cache {human(du(c))}, pack {human(du(pk))}'
        if e.get('pack'): line += f' | presets {res_presets(e["pack"])} | options {len(profile_options(e["pack"]))} | recommended {recommended(e["pack"], dev)}'
        print(line)
    return 0

if __name__ == '__main__':
    if '--selftest' in sys.argv: sys.exit(selftest())
    app = App(); rc = app.run([sys.argv[0]])
    if app.after:   # Play: the game in this process's place (Steam follows it as the shortcut's own process)
        os.execv(app.after[0], app.after)
    sys.exit(rc)
