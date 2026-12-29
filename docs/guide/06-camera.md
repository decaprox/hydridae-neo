# Tutorial: measure with a camera

You will find a moving object in the picture and draw its path. The patch has its own test picture, a ball that bounces, so no camera is needed.

Open [03-camera.hyp](../../examples/guide/03-camera.hyp) and go to the panel.

![The camera picture, the path and the number of objects](images/camera-panel.png)

## How it works

![The camera patch](images/camera.png)

1. `camera` gives the frames. If the patch is slow, it skips frames and does not fall behind.
2. `cv.threshold 128` makes the picture black and white: white where it is brighter than 128.
3. `cv.contours @min_area 30` finds the white areas. Its left outlet is a list, the largest object first, and its right outlet is their number.
4. `get 0` takes the first object. It is a dict with `x y w h area cx cy`; two more `get` take the centre, `cx` and `cy`.
5. `pack` makes a point of them and `xy` draws the path. The `trigger` sees to it that `cy` arrives first, because only the left inlet of `pack` sends.

With no object in the picture `get 0` sends the empty list out of its right outlet, and nothing is drawn.

## A real camera

Select the `camera` box and choose `@source` in the inspector: it lists the cameras of the computer with the engine. A network camera is `@source rtsp://…`.

Then adapt the threshold to your light. Connect a slider to the right inlet and watch the mask:

```hyd
[slider 128 @min 0 @max 255 @int]
[camera @source test] → [cv.threshold 128] → [video @label mask]
```

If the light changes during the day, `cv.otsu` chooses the level itself. To find something by its colour, use `cv.inrange`:

```hyd
[camera @source test] → [cv.inrange 100 120 70 130 255 255] → [cv.contours @min_area 200]
```

## Pixels into millimetres

Put a ruler where the object moves and measure how many pixels are in 10 mm. If it is 84:

```hyd
[get cx] → [expr x * 10 / 84] → [display @unit mm @decimals 1]
```

This is right only in the plane where the ruler lay, and near the middle of a wide lens.

## Other measurements

- **Brightness of a place**: `cv.stats` with a rectangle on its right inlet. Drag the rectangle over a `video` in a locked patch: it comes out of its outlet. `examples/camera.hyp` does this.
- **Is anything moving**: `cv.diff`, the right outlet, from 0 to 1.
- **A picture every minute**: `image.record`, see [Recipes](08-recipes.md#take-a-picture-every-minute).
