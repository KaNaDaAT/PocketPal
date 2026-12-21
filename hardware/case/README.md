# PocketPal case

A 3D-printed case for the Waveshare ESP32-S3-Touch-AMOLED-1.75: a rounded shell around the
round screen, a back cover, and a stand that folds out on a hinge.

<p align="center">
  <img src="images/case-front.png" width="32%" alt="The case from the front, with the round screen opening">
  <img src="images/case-back.png" width="32%" alt="The case from the back, with the stand folded out">
  <img src="images/case-plate.png" width="32%" alt="All parts laid out on one print plate">
</p>

<p align="center">
  <img src="../../docs/images/photos/pocketpal-parts.jpg" width="60%" alt="The printed parts next to the board and its battery, before assembly">
</p>

## Files

All files are in millimetres.

| File | What |
|---|---|
| [`pocketpal-case-all-parts.3mf`](pocketpal-case-all-parts.3mf) | Every part on one plate (130 x 152 mm), each as its own object. Open this in the slicer to print the whole case |
| [`pocketpal-case-all-parts.stl`](pocketpal-case-all-parts.stl) | The same plate as one STL, for slicers without 3MF |
| [`parts/`](parts) | Each part as its own STL, to print or reprint one at a time |
| [`pocketpal-case-assembled.stl`](pocketpal-case-assembled.stl) | The case put together, to look at, not to print |

## Parts

| Part | Size (mm) | What it is |
|---|---|---|
| `front` | 54.3 x 76.3 x 27.8 | The front shell, with the round screen opening and the speaker slots |
| `frame` | 48.8 x 66.3 x 13.8 | The inner frame that holds the board |
| `lid` | 52.7 x 70.0 x 16.4 | The back cover, with the hinge for the stand |
| `leg` | 14.6 x 14.0 x 47.1 | The stand that folds out |
| `pin` | 25.9 x 7.5 x 7.5 | The hinge pin for the stand |
| `plunger1d` | 9.8 x 8.4 x 6.0 | Pusher for one of the side buttons |
| `plunger2d` | 6.9 x 6.4 x 6.0 | Pusher for the other side button |

The parts are exported in the orientation they are modelled in, standing on the plate. Turn them
in the slicer if your printer prefers another side down. Every part is a closed solid.

The case files are under the repository's [MIT license](../../LICENSE). Credit PocketPal when you
share a print or a remix.
