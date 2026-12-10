# Title presentation data

The shared launcher reads optional `application` defaults from the title profile:

| Field | Meaning | Default for existing profiles |
| --- | --- | --- |
| `native_fps` | Game's native cadence and the native presentation choice | 30 |
| `internal_scale` | Initial internal rendering scale, 1 through 4 | 2 |
| `interpolation_fps` | Initial presentation choice: native, 60 or 120 | 60 |

Only rates above the declared native cadence request the existing shared
interpolator. Native and Off both disable generated frames. The launcher omits
duplicate or lower-rate interpolation choices. These are presentation settings;
they never change the game's simulation rate. Existing saved choices take
precedence over the initial defaults.

For a 60 fps title starting at native resolution with 120 fps presentation:

```json
"application": {
  "native_fps": 60,
  "internal_scale": 1,
  "interpolation_fps": 120,
  "widescreen": false
}
```

`widescreen: false` hides the widescreen mod and keeps the original aspect path.
Declare widescreen support only when the title supplies its framing data/hooks.
No launcher or presentation implementation belongs in the title repository.

Function-native titles needing no custom hook bodies may omit `build.hooks`.
The shared generator still consumes their symbols, native binding declarations
and optional decomp overlay; no empty game-owned hook file is required.
