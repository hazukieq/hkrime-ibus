import Gio from 'gi://Gio';
import St from 'gi://St';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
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

        this._origUserArrowSide = null;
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
        this._settings = null;
        this._ifaceSettings = null;
    }

    _getPopup() {
        return Main.panel?.statusArea?.keyboard?._inputSourceManager?._ibusManager?._candidatePopup ?? null;
    }

    _updateArrowSide(popup, sourceActor) {
        const actor = sourceActor ?? popup._dummyCursor;
        if (!actor) return;
        let [cx, cy] = actor.get_transformed_position();
        if (cx === 0 && cy === 0 && (actor.x !== 0 || actor.y !== 0)) {
            cx = actor.x;
            cy = actor.y;
        }
        const cw = actor.width || 0;
        const ch = actor.height || 20;
        if (cx === 0 && cy === 0 && cw === 0 && actor.height === 0) return;

        const idx = Main.layoutManager.findIndexForActor(actor);
        const workArea = idx >= 0
            ? Main.layoutManager.getWorkAreaForMonitor(idx)
            : Main.layoutManager.getWorkAreaForMonitor(Main.layoutManager.primaryIndex);
        if (!workArea) return;

        const spaceBelow = (workArea.y + workArea.height) - (cy + ch);
        const spaceAbove = cy - workArea.y;
        const popupH = Math.max(popup.height || 0, 220);

        if (this._latchedSide === St.Side.BOTTOM) {
            if (spaceBelow >= popupH + 48) {
                this._latchedSide = St.Side.TOP;
            }
        } else {
            if (spaceBelow < popupH && spaceAbove > spaceBelow) {
                this._latchedSide = St.Side.BOTTOM;
            } else {
                this._latchedSide = St.Side.TOP;
            }
        }
        popup._userArrowSide = this._latchedSide;
        popup._arrowSide = this._latchedSide;
    }

    _installPositionStabilizer() {
        const popup = this._getPopup();
        if (!popup || this._origSetPosition) return;

        this._origUserArrowSide = popup._userArrowSide ?? St.Side.TOP;
        this._origSetPosition = popup.setPosition.bind(popup);
        this._origOpen = popup.open.bind(popup);
        this._latchedSide = null;

        const self = this;
        popup.setPosition = function (sourceActor, alignment) {
            self._updateArrowSide(popup, sourceActor);
            return self._origSetPosition(sourceActor, alignment);
        };
        popup.open = function (animate, onComplete) {
            self._updateArrowSide(popup, popup._dummyCursor);
            return self._origOpen(animate, onComplete);
        };

        this._popupSignals = [
            [popup, popup.connect('notify::visible', () => {
                if (!popup.visible) {
                    this._latchedSide = null;
                    if (this._origUserArrowSide !== null) {
                        popup._userArrowSide = this._origUserArrowSide;
                    }
                }
            })],
            [global.display, global.display.connect('notify::focus-window', () => {
                this._latchedSide = null;
                if (this._origUserArrowSide !== null) {
                    popup._userArrowSide = this._origUserArrowSide;
                }
            })],
        ];
    }

    _removePositionStabilizer() {
        if (this._popupSignals) {
            for (const [obj, id] of this._popupSignals) {
                obj.disconnect(id);
            }
            this._popupSignals = null;
        }
        const popup = this._getPopup();
        if (popup) {
            if (this._origSetPosition) {
                popup.setPosition = this._origSetPosition;
            }
            if (this._origOpen) {
                popup.open = this._origOpen;
            }
            if (this._origUserArrowSide !== null) {
                popup._userArrowSide = this._origUserArrowSide;
            }
        }
        this._origSetPosition = null;
        this._origOpen = null;
        this._origUserArrowSide = null;
        this._latchedSide = null;
    }

    _clearClasses() {
        const popup = this._getPopup();
        if (popup && this._appliedClasses) {
            for (const cls of this._appliedClasses) {
                popup.remove_style_class_name(cls);
            }
        }
        this._appliedClasses = [];
        this._setPageButtonsHidden(false);
    }

    _setPageButtonsHidden(hidden) {
        const btnBox = this._getPopup()?._candidateArea?._buttonBox;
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
        const popup = this._getPopup();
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
