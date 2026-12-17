// Keyboard helpers for desktop viewers: the immersive-keyboard preference and the
// key combinations offered in the toolbar's Keys menu.

const IMMERSIVE_KEY = 'tailremote.immersive';

export function immersiveKeyboardEnabled() {
  try {
    return localStorage.getItem(IMMERSIVE_KEY) !== '0';
  } catch {
    return true;
  }
}

export function setImmersiveKeyboardEnabled(enabled) {
  try {
    localStorage.setItem(IMMERSIVE_KEY, enabled ? '1' : '0');
  } catch {}
}

// [label, codes pressed in order and released in reverse]. 'sas' is handled separately.
export const KEY_COMBOS = [
  ['Ctrl+Alt+Del', 'sas'],
  ['Ctrl+Shift+Esc', ['ControlLeft', 'ShiftLeft', 'Escape']],
  ['Alt+Tab', ['AltLeft', 'Tab']],
  ['Alt+F4', ['AltLeft', 'F4']],
  ['Win', ['MetaLeft']],
  ['Win+Tab', ['MetaLeft', 'Tab']],
  ['Win+D', ['MetaLeft', 'KeyD']],
  ['Win+E', ['MetaLeft', 'KeyE']],
  ['Win+R', ['MetaLeft', 'KeyR']],
  ['Win+Shift+S', ['MetaLeft', 'ShiftLeft', 'KeyS']],
  ['PrtScn', ['PrintScreen']],
  ['Esc', ['Escape']],
];
