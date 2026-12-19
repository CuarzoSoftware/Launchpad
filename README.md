# Launchpad

<p align="left">
  <a href="https://github.com/CuarzoSoftware/Launchpad/blob/main/LICENSE">
    <img src="https://img.shields.io/badge/license-LGPLv2.1-blue.svg" alt="Launchpad is released under the LGPLv2.1 license." />
  </a>
</p>

> This project is part of the [Cuarzo Framework](https://cuarzosoftware.github.io/CuarzoSoftware/). Follow the instructions there to build and install it.

The app launcher of Cuarzo OS (`cz-launchpad`), built on Marco and Kay, like macOS's Launchpad: every app, in pages, over the blurred desktop picture.

- **Showing:** a layer surface covering the screen fades in over the blurred desktop picture. The picture (or color) is the one chosen in Desk, loaded and blurred by Launchpad itself: the compositor's blur isn't used.
- **Pages:** 7 x 5 apps or groups each. Change page by dragging them sideways (from where there's no app; a flick is enough), scrolling horizontally with two fingers, the wheel, Ctrl + Left / Right, Page Up / Down, the arrows while the search field is empty, or the dots.
- **Icons** load in the background, a few at a time between frames: the pages show right away, with a spinner where an icon is still loading.
- **Search:** typing shows the matching apps (by name, generic name and keywords). Enter opens the first one.
- **Groups:** clicking one shows its apps in a panel. Its name, above the panel, can be edited.
- **Arranging:** drag an app or a group to move it, the others make room. Hold an app over another one for a moment to group them, or over a group to add it. Hold it at the left or right edge of the screen to change page. Drag an app out of its group's panel to take it out. Drag an app to the dock (Shelf) to keep it there.
- **Hiding:** Escape (it first closes the group, then clears the search), clicking outside the apps, or opening an app.

The first time, the usual apps found installed go on the first page, and the rest on the second one, grouped by their main category (the `Categories` of their desktop entries). The arrangement is saved in `~/.config/cz-launchpad/layout`. Apps installed later go to their category's group, or after the last item.

## Running

Crystals starts it hidden with the rest of the desktop (`cz-launchpad.service`, or `cz-launchpad --background`). It's shown and hidden with:

- **F4** (alone: with a modifier the key is the apps', e.g. Alt+F4).
- **A four finger pinch** on the trackpad (spreading the fingers hides it). It can be turned off in System Settings (Trackpad).
- **Its tile in the dock**, right after Desk's.
- Running `cz-launchpad`: it toggles the one already running.

## D-Bus

`org.cuarzo.Launchpad` at `/org/cuarzo/Launchpad`:

| Member | Description |
| --- | --- |
| `Toggle(s screen)`, `Show(s screen)` | On the screen with that name (e.g. `DP-1`), or the one the compositor chooses if the name is empty or not found |
| `Hide()` | Hides it |
| `AppLaunched(s app id)` | Signal: the user opened that app (Crystals shows its first window wherever it opens) |

```sh
gdbus call --session -d org.cuarzo.Launchpad -o /org/cuarzo/Launchpad -m org.cuarzo.Launchpad.Toggle ""
```

## Building

It's built as part of the Cuarzo meta project (`with_launchpad` option).

## License

Released under the GNU Lesser General Public License v2.1. See [LICENSE](LICENSE).
