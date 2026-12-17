import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import St from 'gi://St';
import * as IBusManager from 'resource:///org/gnome/shell/misc/ibusManager.js';
import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';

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
        this._apply();
    }

    disable() {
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
            if (this._manager?._currentEngineName !== 'rime' ||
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
                if (!popup.visible || this._relayoutId ||
                    this._manager._currentEngineName !== 'rime')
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

    _clearClasses() {
        const popup = this._popup;
        if (popup && this._appliedClasses) {
            for (const cls of this._appliedClasses) {
                popup.remove_style_class_name(cls);
            }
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

    _apply() {
        this._clearClasses();
        const popup = this._popup;
        if (!popup || !this._settings) {
            return;
        }

        const themeId = this._settings.get_string('theme-id');
        if (!VALID_THEMES.has(themeId)) {
            return;
        }

        const colorMode = this._settings.get_string('color-mode');
        const variant = this._resolveVariant(themeId, colorMode);
        const classes = ['hkrime-popup', `hkrime-theme-${variant}`];
        for (const cls of classes) {
            popup.add_style_class_name(cls);
        }
        this._appliedClasses = classes;
        this._setPageButtonsHidden(true);
    }
}
