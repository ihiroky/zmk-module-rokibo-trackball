# zmk-module-rokibo-trackball

Input processor for the Rokibo trackball. While one of the scroll layers is
the highest active layer, it turns trackball motion into wheel ticks. The
scroll layers, the scroll threshold and the horizontal direction can be
changed from Rokibo Studio.

## Usage

```dts
/ {
    trackball_motion: trackball_motion {
        compatible = "rokibo,input-processor-trackball";
        #input-processor-cells = <0>;
        scroll-layers = <6>;  // layer IDs
        scroll-tick = <16>;   // sensor counts per wheel tick
        invert-scroll-x;
    };
};
```

Put the processor first in the listener's `input-processors`.

To edit the settings from Studio, enable on the central:

```conf
CONFIG_ZMK_STUDIO=y
CONFIG_ZMK_CUSTOM_SETTINGS=y
CONFIG_ZMK_ROKIBO_TRACKBALL_STUDIO_RPC=y
```

## Studio RPC

Subsystem `rokibo__trackball`, messages in
[trackball.proto](proto/rokibo/trackball/trackball.proto). `GetInfo` returns
the current and devicetree settings; `SetConfig` changes them in RAM; `Save`
and `Discard` store or drop the change. Changes need an unlocked Studio
session.

The settings are custom settings `scroll_layers`, `scroll_tick` and
`invert_scroll_x` in the `rokibo__trackball` namespace.

## Tests

`tests/studio/rpc` calls the RPC handler on native_sim and checks the reply,
the settings the processor uses, and what Save writes.
Run them in the ZMK build container. `west.yml` pins the ZMK workspace,
which is kept in `.zmk/`:

```sh
docker run --rm --user "$(id -u):$(id -g)" \
  -e XDG_CACHE_HOME=/tmp/zephyr-cache -v "$PWD:/repo" -w /repo \
  zmkfirmware/zmk-build-arm:4.1@sha256:edb1c953438c6f720ddb79c3762f3972013b7fbbaf4fff3592fc869983e7afc5 \
  python3 scripts/run-tests.py
```

Pass case directories, such as `tests/studio`, to run only those cases.
