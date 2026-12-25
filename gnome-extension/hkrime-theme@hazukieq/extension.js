import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import GObject from 'gi://GObject';
import IBus from 'gi://IBus';
import Pango from 'gi://Pango';
import St from 'gi://St';
import * as IBusManager from 'resource:///org/gnome/shell/misc/ibusManager.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';

const MarqueeViewport = GObject.registerClass(
class HkrimeMarqueeViewport extends St.Widget {
    _init(params = {}) {
        super._init({
            clip_to_allocation: true,
            y_align: Clutter.ActorAlign.CENTER,
            ...params,
        });
        this._fixedWidth = -1;
    }

    setFixedWidth(w) {
        if (this._fixedWidth === w)
            return;
        this._fixedWidth = w;
        this.queue_relayout();
    }

    vfunc_get_preferred_width(forHeight) {
        if (this._fixedWidth > 0)
            return [this._fixedWidth, this._fixedWidth];
        const child = this.get_first_child();
        if (!child)
            return [0, 0];
        return child.get_preferred_width(forHeight);
    }

    vfunc_get_preferred_height(forWidth) {
        const child = this.get_first_child();
        if (!child)
            return [0, 0];
        return child.get_preferred_height(forWidth);
    }

    vfunc_allocate(box) {
        this.set_allocation(box);
        const child = this.get_first_child();
        if (!child)
            return;
        const availW = box.get_width();
        const availH = box.get_height();
        const [, natW] = child.get_preferred_width(-1);
        const [, natH] = child.get_preferred_height(-1);
        const childW = this._fixedWidth > 0 ? Math.max(availW, Math.ceil(natW)) : availW;
        const childH = Math.min(availH, Math.ceil(natH));
        const y = Math.max(0, Math.floor((availH - childH) / 2));
        child.allocate(new Clutter.ActorBox({
            x1: 0,
            y1: y,
            x2: childW,
            y2: y + childH,
        }));
    }
});

const VALID_THEMES = new Set([
    'default',
    'dark',
    'classic',
    'sakura',
    'matcha',
    'classic_blue',
    'github',
    'md3',
]);

export default class HkrimeThemeExtension extends Extension {
    enable() {
        this._settings = this.getSettings();
        this._ifaceSettings = new Gio.Settings({schema_id: 'org.gnome.desktop.interface'});
        this._appliedClasses = [];

        this._signals = [
            [this._settings, this._settings.connect('changed::theme-id', () => this._apply())],
            [this._settings, this._settings.connect('changed::color-mode', () => this._apply())],
            [this._ifaceSettings, this._ifaceSettings.connect('changed::color-scheme', () => this._apply())],
        ];

        this._manager = IBusManager.getIBusManager();
        this._popup = this._manager?._candidatePopup;
        this._installPositionStabilizer();
        this._installCandidateMarquee();
        this._installPanelBrand();
        this._installToolWindowAutoFocus();
        this._apply();
    }

    disable() {
        this._removeToolWindowAutoFocus();
        this._removePanelBrand();
        this._removeCandidateMarquee();
        this._removePositionStabilizer();
        if (this._signals) {
            for (const [obj, id] of this._signals) {
                obj.disconnect(id);
            }
            this._signals = null;
        }
        this._clearClasses();
        this._popup = null;
        this._manager = null;
        this._settings = null;
        this._ifaceSettings = null;
    }

    _installPositionStabilizer() {
        const popup = this._popup;
        if (typeof popup?._calculateArrowSide !== 'function')
            return;

        // BoxPointer has measured the current candidates and selected the
        // cursor's monitor by this point. Leave allocation and repaint to Shell.
        const original = popup._calculateArrowSide;
        const reset = () => {
            this._above = false;
        };
        reset();
        this._calculateSide = side => {
            const area = popup._workArea;
            const cursor = popup._sourceExtents;
            const eng = this._manager?._currentEngineName;
            if (eng !== 'hkrime' ||
                side !== St.Side.TOP || !area || !cursor)
                return original.call(popup, side);

            const top = cursor.get_top_left().y;
            const bottom = cursor.get_bottom_right().y;
            const height = popup.get_preferred_size()[3] +
                popup.get_theme_node().get_length('-boxpointer-gap');
            if (!(height > 0 && top >= area.y && bottom <= area.y + area.height))
                return original.call(popup, side);

            const above = top - area.y;
            const below = area.y + area.height - bottom;
            // Keep a short last page on the same side until the popup closes.
            this._above = above >= height
                ? this._above || below < height
                : below < height && above > below;
            return this._above ? St.Side.BOTTOM : St.Side.TOP;
        };
        this._originalSide = original;
        popup._calculateArrowSide = this._calculateSide;
        this._signals.push(
            [popup, popup.connect('notify::visible', reset)],
            [this._manager, this._manager.connect('focus-out', reset)],
            [global.display, global.display.connect('notify::focus-window', reset)]
        );
        // Shell can allocate the popup before the invisible cursor actor.
        // Recheck once after that actor moves, outside the allocation pass.
        const cursor = popup._dummyCursor;
        if (cursor) {
            const id = cursor.connect('notify::allocation', () => {
                const eng = this._manager?._currentEngineName;
                if (!popup.visible || this._relayoutId ||
                    eng !== 'hkrime')
                    return;
                this._relayoutId = GLib.idle_add(GLib.PRIORITY_HIGH_IDLE, () => {
                    this._relayoutId = 0;
                    if (popup.visible)
                        popup.queue_relayout();
                    return GLib.SOURCE_REMOVE;
                });
            });
            this._signals.push([cursor, id]);
        }
        popup.queue_relayout();
    }

    _installCandidateMarquee() {
        const popup = this._popup;
        const area = popup?._candidateArea;
        if (!area || !Array.isArray(area._candidateBoxes))
            return;

        this._marqueeDelayId = 0;
        this._marqueePauseIds = new Set();
        this._marqueeActive = false;
        this._marqueeWrapped = [];

        if (popup._preeditText?.clutter_text) {
            this._origPreeditEllipsize = popup._preeditText.clutter_text.ellipsize;
            popup._preeditText.clutter_text.ellipsize = Pango.EllipsizeMode.START;
        }

        for (const box of area._candidateBoxes) {
            const label = box._candidateLabel;
            if (!label || box._hkClip) continue;

            if (box._indexLabel?.clutter_text) {
                box._indexLabel.clutter_text.ellipsize = Pango.EllipsizeMode.NONE;
            }

            const clip = new MarqueeViewport({
                style_class: 'hkrime-marquee-clip',
            });
            const track = new St.BoxLayout({
                style_class: 'hkrime-marquee-track',
                x_align: Clutter.ActorAlign.START,
                y_align: Clutter.ActorAlign.CENTER,
            });
            const clone = new St.Label({
                style_class: 'candidate-label',
                visible: false,
            });
            clone.clutter_text.ellipsize = Pango.EllipsizeMode.NONE;

            box.remove_child(label);
            track.add_child(label);
            track.add_child(clone);
            clip.add_child(track);
            box.add_child(clip);

            box._hkClip = clip;
            box._hkTrack = track;
            box._hkClone = clone;
            this._marqueeWrapped.push(box);
        }

        const origSetOrientation = area.setOrientation.bind(area);
        this._origSetOrientation = area.setOrientation;
        area.setOrientation = orientation => {
            origSetOrientation(orientation);
            const isVert = orientation !== IBus.Orientation.HORIZONTAL;
            if (isVert) popup.add_style_class_name('hkrime-vertical');
            else popup.remove_style_class_name('hkrime-vertical');
        };
        if (area._orientation !== IBus.Orientation.HORIZONTAL) {
            popup.add_style_class_name('hkrime-vertical');
        }

        const origSetCandidates = area.setCandidates.bind(area);
        this._origSetCandidates = area.setCandidates;
        area.setCandidates = (indexes, candidates, cursorPosition, cursorVisible) => {
            this._stopCandidateMarquee();
            origSetCandidates(indexes, candidates, cursorPosition, cursorVisible);
            if (this._manager?._currentEngineName !== 'hkrime') {
                for (const box of this._marqueeWrapped) {
                    box._hkClip.setFixedWidth(-1);
                    box._candidateLabel.set_width(-1);
                    box._candidateLabel.clutter_text.ellipsize = Pango.EllipsizeMode.END;
                }
                return;
            }
            this._scheduleCandidateMarquee(area);
        };

        this._marqueeVisId = popup.connect('notify::visible', () => {
            if (!popup.visible)
                this._stopCandidateMarquee();
        });
    }

    _stopCandidateMarquee() {
        this._marqueeActive = false;
        if (this._marqueeDelayId) {
            GLib.Source.remove(this._marqueeDelayId);
            this._marqueeDelayId = 0;
        }
        if (this._marqueePauseIds) {
            for (const id of this._marqueePauseIds) {
                GLib.Source.remove(id);
            }
            this._marqueePauseIds.clear();
        }
        if (this._marqueeWrapped) {
            for (const box of this._marqueeWrapped) {
                if (box._hkTrack) {
                    box._hkTrack.remove_all_transitions();
                    box._hkTrack.translation_x = 0;
                }
                if (box._hkClone) {
                    box._hkClone.visible = false;
                }
            }
        }
    }

    _scheduleCandidateMarquee(area) {
        const isHoriz = area._orientation === IBus.Orientation.HORIZONTAL;
        const maxW = isHoriz ? 148 : 212;
        const overflowing = [];

        for (const box of this._marqueeWrapped) {
            if (!box.visible) {
                box._hkClip.setFixedWidth(-1);
                box._candidateLabel.set_width(-1);
                continue;
            }
            const label = box._candidateLabel;
            label.set_width(-1);
            label.clutter_text.ellipsize = Pango.EllipsizeMode.NONE;
            const [, natW] = label.get_preferred_width(-1);
            const fullW = Math.ceil(natW);

            if (fullW > maxW + 1) {
                box._hkClip.setFixedWidth(maxW);
                label.set_width(maxW);
                label.clutter_text.ellipsize = Pango.EllipsizeMode.END;
                overflowing.push({box, fullW, maxW});
            } else {
                box._hkClip.setFixedWidth(-1);
                label.set_width(-1);
                label.clutter_text.ellipsize = Pango.EllipsizeMode.NONE;
            }
        }

        if (overflowing.length === 0)
            return;

        this._marqueeDelayId = GLib.timeout_add(GLib.PRIORITY_DEFAULT, 650, () => {
            this._marqueeDelayId = 0;
            if (!this._popup?.visible)
                return GLib.SOURCE_REMOVE;
            this._marqueeActive = true;
            const GAP_PX = 32;
            const SPEED_PX_PER_SEC = 36;
            const LOOP_PAUSE_MS = 900;

            for (const {box, fullW} of overflowing) {
                const label = box._candidateLabel;
                const clone = box._hkClone;
                const track = box._hkTrack;
                label.set_width(fullW);
                label.clutter_text.ellipsize = Pango.EllipsizeMode.NONE;
                clone.text = label.text;
                clone.set_width(fullW);
                clone.clutter_text.ellipsize = Pango.EllipsizeMode.NONE;
                clone.visible = true;

                const cycleDist = fullW + GAP_PX;
                const scrollMs = Math.max(100, Math.round((cycleDist / SPEED_PX_PER_SEC) * 1000));
                const runCycle = () => {
                    if (!this._marqueeActive || !this._popup?.visible)
                        return;
                    track.translation_x = 0;
                    track.ease({
                        translation_x: -cycleDist,
                        duration: scrollMs,
                        mode: Clutter.AnimationMode.LINEAR,
                        onComplete: () => {
                            if (!this._marqueeActive || !this._popup?.visible)
                                return;
                            track.translation_x = 0;
                            const pid = GLib.timeout_add(GLib.PRIORITY_DEFAULT, LOOP_PAUSE_MS, () => {
                                this._marqueePauseIds.delete(pid);
                                runCycle();
                                return GLib.SOURCE_REMOVE;
                            });
                            this._marqueePauseIds.add(pid);
                        },
                    });
                };
                runCycle();
            }
            return GLib.SOURCE_REMOVE;
        });
    }

    _removeCandidateMarquee() {
        this._stopCandidateMarquee();
        const popup = this._popup;
        const area = popup?._candidateArea;
        if (this._marqueeVisId && popup) {
            popup.disconnect(this._marqueeVisId);
            this._marqueeVisId = 0;
        }
        if (area && this._origSetCandidates) {
            area.setCandidates = this._origSetCandidates;
            this._origSetCandidates = null;
        }
        if (area && this._origSetOrientation) {
            area.setOrientation = this._origSetOrientation;
            this._origSetOrientation = null;
        }
        if (popup) {
            popup.remove_style_class_name('hkrime-vertical');
            if (popup._preeditText?.clutter_text && this._origPreeditEllipsize !== undefined) {
                popup._preeditText.clutter_text.ellipsize = this._origPreeditEllipsize;
            }
        }
        if (this._marqueeWrapped) {
            for (const box of this._marqueeWrapped) {
                const label = box._candidateLabel;
                if (box._hkTrack && label && label.get_parent() === box._hkTrack) {
                    box._hkTrack.remove_child(label);
                }
                if (box._hkClip) {
                    box.remove_child(box._hkClip);
                    box._hkClip.destroy();
                }
                if (label) {
                    label.set_width(-1);
                    label.clutter_text.ellipsize = Pango.EllipsizeMode.END;
                    box.add_child(label);
                }
                delete box._hkClip;
                delete box._hkTrack;
                delete box._hkClone;
            }
            this._marqueeWrapped = null;
        }
    }

    _removePositionStabilizer() {
        if (this._relayoutId) {
            GLib.Source.remove(this._relayoutId);
            this._relayoutId = 0;
        }
        if (this._calculateSide && this._popup._calculateArrowSide === this._calculateSide) {
            this._popup._calculateArrowSide = this._originalSide;
            this._popup.queue_relayout();
        }
        this._calculateSide = null;
        this._originalSide = null;
    }

    _installPanelBrand() {
        this._brandSignals = [];
        this._panelIcon = null;
        this._menuIcon = null;
        this._brandedLabel = null;
        this._brandedMenuIndicator = null;
        this._brandedMenuLabel = null;
        this._originalMenuText = null;
        this._symbolicGicon = null;

        try {
            const iconFile = this.dir.get_child('icons').get_child('hkrime-symbolic.svg');
            if (!iconFile.query_exists(null))
                return;
            this._symbolicGicon = new Gio.FileIcon({file: iconFile});

            const kb = Main.panel?.statusArea?.keyboard;
            const ism = kb?._inputSourceManager;
            if (!kb || !ism)
                return;

            const refresh = () => this._syncPanelBrand();
            this._brandSignals.push(
                [ism, ism.connect('sources-changed', refresh)],
                [ism, ism.connect('current-source-changed', refresh)]
            );
            this._syncPanelBrand();
        } catch (e) {
            logError(e, 'hkrime-theme: panel branding init failed');
        }
    }

    _clearPanelBrandActors() {
        const panelIcon = this._panelIcon;
        this._panelIcon = null;
        if (panelIcon) {
            try { panelIcon.destroy(); } catch (_) {}
        }
        const menuIcon = this._menuIcon;
        this._menuIcon = null;
        if (menuIcon) {
            try { menuIcon.destroy(); } catch (_) {}
        }
        const label = this._brandedLabel;
        this._brandedLabel = null;
        if (label) {
            try {
                const kb = Main.panel?.statusArea?.keyboard;
                const cur = kb?._inputSourceManager?.currentSource;
                if (cur && kb._indicatorLabels?.[cur.index] === label)
                    label.show();
            } catch (_) {}
        }
        const menuIndicator = this._brandedMenuIndicator;
        this._brandedMenuIndicator = null;
        if (menuIndicator) {
            try { menuIndicator.show(); } catch (_) {}
        }
        const menuLabel = this._brandedMenuLabel;
        const origText = this._originalMenuText;
        this._brandedMenuLabel = null;
        this._originalMenuText = null;
        if (menuLabel && origText !== null) {
            try { menuLabel.set_text(origText); } catch (_) {}
        }
    }

    _removePanelBrand() {
        if (this._brandSignals) {
            for (const [obj, id] of this._brandSignals) {
                try {
                    obj.disconnect(id);
                } catch (_) {}
            }
            this._brandSignals = null;
        }
        this._clearPanelBrandActors();
        this._symbolicGicon = null;
    }

    _syncPanelBrand() {
        this._clearPanelBrandActors();
        try {
            const kb = Main.panel?.statusArea?.keyboard;
            const ism = kb?._inputSourceManager;
            if (!kb || !ism || !this._symbolicGicon)
                return;

            const sources = ism.inputSources || {};
            let rimeIndex = null;
            for (const i in sources) {
                const src = sources[i];
                if (src && src.type === 'ibus' && src.id === 'hkrime') {
                    rimeIndex = i;
                    break;
                }
            }
            if (rimeIndex === null)
                return;

            const menuItem = kb._menuItems?.[rimeIndex];
            if (menuItem) {
                if (menuItem.label) {
                    const txt = menuItem.label.get_text();
                    if (txt && txt.includes('Rime')) {
                        this._brandedMenuLabel = menuItem.label;
                        this._originalMenuText = txt;
                        menuItem.label.connect('destroy', () => {
                            if (this._brandedMenuLabel === menuItem.label) {
                                this._brandedMenuLabel = null;
                                this._originalMenuText = null;
                            }
                        });
                        menuItem.label.set_text(txt.replace(/\bRime\b/g, 'HKRIME'));
                    }
                }
                if (menuItem.indicator) {
                    this._brandedMenuIndicator = menuItem.indicator;
                    menuItem.indicator.connect('destroy', () => {
                        if (this._brandedMenuIndicator === menuItem.indicator)
                            this._brandedMenuIndicator = null;
                    });
                    menuItem.indicator.hide();
                    this._menuIcon = new St.Icon({
                        gicon: this._symbolicGicon,
                        icon_size: 16,
                        style_class: 'popup-menu-icon',
                    });
                    const createdMenuIcon = this._menuIcon;
                    createdMenuIcon.connect('destroy', () => {
                        if (this._menuIcon === createdMenuIcon)
                            this._menuIcon = null;
                    });
                    menuItem.add_child(createdMenuIcon);
                }
            }

            const cur = ism.currentSource;
            const isRimeActive = cur && String(cur.index) === String(rimeIndex);
            const indicatorLabel = kb._indicatorLabels?.[rimeIndex];
            if (isRimeActive && indicatorLabel && kb._container) {
                this._brandedLabel = indicatorLabel;
                indicatorLabel.connect('destroy', () => {
                    if (this._brandedLabel === indicatorLabel)
                        this._brandedLabel = null;
                });
                indicatorLabel.hide();
                this._panelIcon = new St.Icon({
                    gicon: this._symbolicGicon,
                    icon_size: 16,
                    style_class: 'system-status-icon',
                });
                const createdPanelIcon = this._panelIcon;
                createdPanelIcon.connect('destroy', () => {
                    if (this._panelIcon === createdPanelIcon)
                        this._panelIcon = null;
                });
                kb._container.add_child(createdPanelIcon);
            }
        } catch (e) {
            logError(e, 'hkrime-theme: panel branding sync failed');
        }
    }

    _installToolWindowAutoFocus() {
        const TOOL_IDS = new Set([
            'im.hkrime.Symbols',
            'im.hkrime.Clipboard',
            'im.hkrime.Handwriting',
            'im.hkrime.Setup',
            'ibus-setup-hkrime',
        ]);
        this._winCreatedId = global.display.connect('window-created', (_display, win) => {
            try {
                const appId = win.get_gtk_application_id?.() || '';
                const wmClass = win.get_wm_class?.() || '';
                if (!TOOL_IDS.has(appId) && !TOOL_IDS.has(wmClass))
                    return;
                GLib.idle_add(GLib.PRIORITY_DEFAULT_IDLE, () => {
                    try {
                        Main.activateWindow(win);
                    } catch (_) {}
                    return GLib.SOURCE_REMOVE;
                });
            } catch (_) {}
        });
    }

    _removeToolWindowAutoFocus() {
        if (this._winCreatedId) {
            global.display.disconnect(this._winCreatedId);
            this._winCreatedId = 0;
        }
    }

    _clearClasses() {
        const popup = this._popup;
        if (popup && this._appliedClasses) {
            for (const cls of this._appliedClasses) {
                popup.remove_style_class_name(cls);
            }
        }
        if (popup?.bin?.child) {
            popup.bin.child.set_style(null);
        }
        if (popup?._preeditText) {
            popup._preeditText.set_style(null);
        }
        this._appliedClasses = [];
        this._setPageButtonsHidden(false);
    }

    _setPageButtonsHidden(hidden) {
        const btnBox = this._popup?._candidateArea?._buttonBox;
        if (!btnBox) return;
        if (hidden) {
            if (!this._btnBoxHookId) {
                this._btnBoxHookId = btnBox.connect('notify::visible', () => {
                    if (btnBox.visible) btnBox.hide();
                });
            }
            btnBox.hide();
        } else {
            if (this._btnBoxHookId) {
                btnBox.disconnect(this._btnBoxHookId);
                this._btnBoxHookId = 0;
            }
        }
    }

    _resolveVariant(themeId, colorMode) {
        if (themeId === 'dark') {
            return 'dark-dark';
        }
        let isDark = false;
        if (colorMode === 'dark') {
            isDark = true;
        } else if (colorMode === 'auto') {
            const scheme = this._ifaceSettings?.get_string('color-scheme') ?? 'default';
            isDark = scheme === 'prefer-dark';
        }
        if (themeId === 'default' && isDark) {
            return 'dark-dark';
        }
        return `${themeId}-${isDark ? 'dark' : 'light'}`;
    }

    _loadUserThemePalette(themeId, isDark) {
        const cfgDir = GLib.build_filenamev([GLib.get_user_config_dir(), 'ibus', 'hkrime']);
        const candidates = [
            GLib.build_filenamev([cfgDir, 'themes', `${themeId}.json`]),
            GLib.build_filenamev([cfgDir, 'theme.json']),
        ];
        const parseHex = raw => {
            if (typeof raw !== 'string') return null;
            let s = raw.trim().replace(/^#/, '').replace(/^0x/i, '');
            if (s.length === 8) s = s.slice(2);
            if (!/^[0-9a-fA-F]{6}$/.test(s)) return null;
            return `#${s.toLowerCase()}`;
        };
        const lum = hex => {
            const n = parseInt(hex.slice(1), 16);
            return (0.2126 * ((n >> 16) & 255) + 0.7152 * ((n >> 8) & 255) + 0.0722 * (n & 255)) / 255.0;
        };
        for (const path of candidates) {
            try {
                const file = Gio.File.new_for_path(path);
                if (!file.query_exists(null)) continue;
                const [ok, bytes] = file.load_contents(null);
                if (!ok) continue;
                const doc = JSON.parse(new TextDecoder('utf-8').decode(bytes));
                let obj = null;
                if (doc?.schemes && doc.schemes[themeId]) obj = doc.schemes[themeId];
                else if (doc?.id === themeId || path.endsWith(`/${themeId}.json`)) obj = doc;
                if (!obj) continue;
                const pal = obj.palette || obj;
                const bg = parseHex(pal.bar) || parseHex(pal.canvas) || '#f6f7fa';
                const border = parseHex(pal.border) || '#d8dce3';
                const text = parseHex(pal.ink) || '#141519';
                const muted = parseHex(pal.secondaryInk) || '#727680';
                const accent = parseHex(pal.accent) || '#007aff';
                if (isDark && lum(bg) >= 0.4) {
                    return {bg: '#20262c', border: '#3a4450', text: '#f5f5f7', muted: '#98989d', accent};
                }
                return {bg, border, text, muted, accent};
            } catch (_) {}
        }
        return null;
    }

    _apply() {
        this._clearClasses();
        const popup = this._popup;
        if (!popup || !this._settings) {
            return;
        }

        const themeId = this._settings.get_string('theme-id');
        const colorMode = this._settings.get_string('color-mode');
        let isDark = false;
        if (colorMode === 'dark') {
            isDark = true;
        } else if (colorMode === 'auto') {
            const scheme = this._ifaceSettings?.get_string('color-scheme') ?? 'default';
            isDark = scheme === 'prefer-dark';
        }

        if (VALID_THEMES.has(themeId)) {
            const variant = this._resolveVariant(themeId, colorMode);
            const classes = ['hkrime-popup', `hkrime-theme-${variant}`];
            for (const cls of classes) {
                popup.add_style_class_name(cls);
            }
            this._appliedClasses = classes;
            this._setPageButtonsHidden(true);
            return;
        }

        const custom = this._loadUserThemePalette(themeId, isDark);
        if (!custom) {
            return;
        }
        const classes = ['hkrime-popup', `hkrime-theme-${isDark ? 'dark-dark' : 'default-light'}`];
        for (const cls of classes) {
            popup.add_style_class_name(cls);
        }
        if (popup.bin?.child) {
            popup.bin.child.set_style(
                `background-color: ${custom.bg}; border-color: ${custom.border}; color: ${custom.text};`
            );
        }
        if (popup._preeditText) {
            popup._preeditText.set_style(`color: ${custom.muted}; border-bottom-color: ${custom.border};`);
        }
        this._appliedClasses = classes;
        this._setPageButtonsHidden(true);
    }
}
