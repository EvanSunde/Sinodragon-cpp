// [device] timing the configurator can tune. Ranges and defaults match the
// loader's (src/config_loader.cpp); the daemon checks them again on save.
export const DEVICE_TIMING = [
  { key: 'frame_interval_ms', label: 'Frame interval', type: 'int', min: 5, max: 200, step: 1, default: 33,
    help: 'Milliseconds between frames for animated effects. Lower = smoother motion but more USB traffic and CPU; 33 is about 30 frames a second, 100 is a calm 10.' },
  { key: 'reactive_frame_interval_ms', label: 'Frame interval while typing', type: 'int', min: 0, max: 200, step: 1, default: 33,
    help: 'Frame interval used for a few seconds after a keypress and during a crossfade, so reactions stay smooth even with a slow ambient frame interval. 0 = never speed up.' },
  { key: 'transition_ms', label: 'Profile crossfade', type: 'int', min: 0, max: 5000, step: 10, default: 350,
    help: 'Milliseconds to crossfade when the profile changes (focusing another window, `sinoctl profile`, a hold ending). 0 cuts instantly. The shortcut overlay, games and Chroma always switch instantly.' },
  { key: 'min_send_interval_ms', label: 'Minimum gap between frames', type: 'int', min: 0, max: 1000, step: 1, default: 33,
    help: 'The shortest gap allowed between two frames sent to the keyboard. Raise it if the keyboard drops off USB under load; lower it only if your keyboard keeps up.' },
  { key: 'brightness', label: 'Brightness at startup', type: 'int', min: 0, max: 100, step: 1, default: 100,
    help: 'Master brightness the daemon starts with, in percent. The slider at the top changes it right now without saving.' },
];
