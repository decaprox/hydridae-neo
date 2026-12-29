# @kernel
arg: k | 3 | the size in pixels; larger works stronger. Also the right inlet
attr: shape | rect | `rect`, `ellipse` or `cross`
attr: iter | 1 | how many times

# camera
> Pictures from a camera: USB, network, Raspberry Pi, or a test picture.
Begin with `@source test`: a test picture needs no camera, and the rest of the patch can be built and tried. Then put in the real one.

If the patch is slower than the camera, pictures are left out. What you see is always the present, never a growing delay. The tutorial is [Measure with a camera](../06-camera.md).

attr: source | test | `test`, `/dev/video0` for USB, `rtsp://…` for a network camera, `libcamera` for a Raspberry Pi camera
attr: width | 640 | pixels across
attr: height | 480 | pixels down
attr: fps | 15 | pictures a second
attr: pattern | ball | the test picture: `ball`, `smpte`, `snow`, `black`, `white`, `red`, `green`, `blue`, `checkers-8`, `circular`, `zone-plate`, `gradient`
attr: pipeline | | a GStreamer source of your own instead of `@source`
msg: start, 1 | start
msg: stop, 0 | stop: the camera is free for other programs
tip: Take the smallest picture that shows what you need. Half the width is a quarter of the work.
tip: Automatic exposure of a cheap camera changes the brightness by itself. For measurements switch it off, for example with `v4l2-ctl`.
see: video, cv.gray, image.save, cv.crop

# image.save
> Writes pictures to files.
JPEG or PNG, by the ending of the name. The path of each file comes out.

arg: path | | the file; `{n}` in it becomes a counter, `{t}` the time in milliseconds: `shot-{n}.png`
attr: every | 0 | at most one picture in so many seconds
tip: It saves **every** picture that comes in. For a single one put a `valve` in front, as in the example.
tip: PNG loses nothing, and is right for measuring. JPEG is smaller.
see: image.record, valve, camera

# image.record
> Takes a picture every few seconds: a time-lapse.
The files `frame-000001.jpg`, `frame-000002.jpg` and so on go into one folder.

arg: directory | | the folder; it is made if it is not there
attr: every | 10 | seconds between two pictures
tip: A film from them: `ffmpeg -framerate 25 -i frame-%06d.jpg film.mp4`.
see: image.save, camera, valve

# cv.gray
> Makes a picture gray.
Most measuring steps look at brightness only. Many of them do this by themselves.

see: cv.channel, cv.convert, cv.threshold

# cv.convert
> Changes how colours are written: HSV, Lab, RGB, gray.
In HSV the first channel is the colour itself, apart from the brightness. That makes "find the red one" work in light and in shadow.

arg: space | | `gray`, `hsv`, `lab`, `rgb` or `bgr`
tip: After it a `video` shows wrong colours. That is right: the numbers now mean something else.
tip: `cv.inrange` turns to HSV by itself.
see: cv.inrange, cv.channel, cv.gray

# cv.channel
> One colour channel as a gray picture.
arg: n | | 0 blue, 1 green, 2 red
tip: Choose the channel in which your object stands out best: a red dye is dark in the green one.
see: cv.gray, cv.convert, cv.stats

# cv.resize
> Makes a picture smaller or larger.
arg: width | | the new width; also the second inlet
arg: height | 0 | the new height; 0 keeps the shape
tip: Making it smaller first is the easiest way to a fast patch.
see: cv.crop, video, camera

# cv.crop
> Cuts out a rectangle.
Everything after it sees only this part, and works faster. The rectangle can come from the mouse: connect the outlet of `video` to the right inlet.

arg: x y w h | the whole picture | the left upper corner, width and height, in pixels
msg: x y w h on the right inlet | another rectangle
tip: Places found in the cut are counted from its own corner. Add x and y to get back.
see: video, cv.resize, cv.stats

# cv.flip
> Mirrors a picture.
arg: direction | h | `h` left and right, `v` up and down, `both`
see: cv.rotate

# cv.rotate
> Turns a picture by a quarter, a half or three quarters.
arg: angle | | 90, 180 or 270 degrees, clockwise
see: cv.flip, cv.crop

# cv.blur
> Softens a picture: every pixel becomes the mean of its surroundings.
Against noise, before a threshold or before looking for edges.

arg: radius | 2 | how far around, in pixels; also the right inlet
see: cv.gaussian, cv.median, cv.sharpen

# cv.gaussian
> Softens a picture with a round, natural blur.
Near pixels count more than far ones, so it leaves fewer traces than `cv.blur`.

arg: ksize | 5 | the size in pixels; even numbers become odd. Also the right inlet
attr: sigma | from the size | the width of the bell
see: cv.blur, cv.median, cv.canny

# cv.median
> Takes specks out and keeps edges sharp.
Single wrong pixels vanish and do not smear. The best first step against "salt and pepper".

arg: ksize | 5 | the size in pixels, odd; also the right inlet
see: cv.gaussian, cv.bilateral, median, cv.morph

# cv.bilateral
> Smooths areas and leaves edges alone.
It averages only pixels of similar brightness. It is slow; make the picture small first.

arg: d | 9 | the size of the surroundings, in pixels
attr: sigma_color | 75 | how different a pixel may be and still count
attr: sigma_space | 75 | how far away it may be
see: cv.median, cv.gaussian

# cv.sharpen
> Makes edges crisper.
It adds the difference to a softened copy.

arg: amount | 1 | how much; also the right inlet
tip: It sharpens noise too. It helps the eye, seldom a measurement.
see: cv.blur, cv.laplacian

# cv.equalize
> Spreads the brightness over the whole range.
A dull picture gets full contrast.

tip: The brightness after it is not a measurement any more.
see: cv.clahe, cv.histogram

# cv.clahe
> Raises the contrast in each part of the picture on its own.
Better than `cv.equalize` when one side is bright and the other in shadow.

arg: clip | 2 | how far the contrast may go; more also raises the noise
attr: tile | 8 | the picture is divided into so many parts each way
see: cv.equalize, cv.adaptive

# cv.threshold
> Black or white: above the level or below.
The step from a picture to a yes or no for each pixel. After it you can count, measure and find.

arg: level | 128 | 0 to 255; also the right inlet
attr: invert | off | white where it is dark
tip: Put a `slider @max 255 @int` on the right inlet and a `video` behind, and find the level by eye.
tip: If the light changes, use `cv.otsu` or `cv.adaptive`.
see: cv.otsu, cv.adaptive, cv.inrange, cv.contours

# cv.otsu
> Black or white, and it finds the level by itself.
It works well when the picture has two kinds of brightness, a thing and its background. The right outlet gives the level it chose.

attr: invert | off | white where it is dark
tip: It always finds a level, even in an empty picture. Check with `cv.coverage` that the result makes sense.
see: cv.threshold, cv.adaptive, cv.histogram

# cv.adaptive
> Black or white with a level of its own for each place.
For writing and lines under uneven light, where one level for the whole picture fails.

arg: block | 11 | the surroundings it compares with, in pixels, odd; larger than the lines you look for
arg: c | 2 | how much darker than the surroundings a pixel has to be
attr: method | mean | `mean` or `gaussian`
attr: invert | off | white where it is dark
see: cv.threshold, cv.otsu, cv.clahe

# cv.inrange
> Finds a colour.
White where all three channels lie between the limits. By default the limits are in HSV: colour 0 to 179, purity 0 to 255, brightness 0 to 255.

arg: lo1 lo2 lo3 | | the lower limits
arg: hi1 hi2 hi3 | | the upper limits
attr: space | hsv | `hsv` or `bgr`
tip: Colours in HSV: red about 0 and 179, yellow 30, green 60, blue 120. Red lies at both ends and may need two `cv.inrange`.
tip: Give wide limits for the brightness and narrow ones for the colour.
see: cv.convert, cv.mask, cv.coverage, cv.contours

# cv.edges
> How strongly the brightness changes at each pixel.
A soft picture of the outlines, without a limit to choose.

see: cv.canny, cv.sobel, cv.laplacian

# cv.canny
> Thin, clean outlines.
Strong edges are kept, weak ones only if they touch a strong one.

arg: lo | 50 | the limit for weak edges; also the right inlet
arg: hi | 150 | the limit for strong edges
tip: Too many lines? Soften with `cv.gaussian` first, then raise the limits.
see: cv.edges, cv.lines, cv.gaussian

# cv.sobel
> Edges in one direction.
`@dx 1` finds upright edges, `@dy 1` lying ones.

attr: dx | 1 | change from left to right
attr: dy | 0 | change from top to bottom
attr: ksize | 3 | the size, odd
see: cv.edges, cv.laplacian, cv.canny

# cv.laplacian
> Fine detail: thin lines and points.
Also a measure of sharpness. A sharp picture gives a bright result, a blurred one a dark one.

attr: ksize | 3 | the size, odd
tip: Focus by numbers: `cv.laplacian`, `cv.stats`, `gauge`. Turn the lens until the needle is highest.
see: cv.sobel, cv.edges, cv.stats

# cv.erode
> Makes white areas thinner.
Small white specks vanish, things that touch come apart.

use: kernel
see: cv.dilate, cv.morph, cv.threshold

# cv.dilate
> Makes white areas thicker.
Small holes close, broken lines join.

use: kernel
see: cv.erode, cv.morph, cv.canny

# cv.morph
> Cleans up a black and white picture.
`open` takes small specks away and leaves the large things as they were. `close` fills small holes. Put it between the threshold and `cv.contours`.

arg: operation | | `open`, `close`, `erode`, `dilate`, `gradient` (the outline), `tophat` (small bright things), `blackhat` (small dark things)
use: kernel
tip: Choose `k` a little larger than the specks and smaller than the things you want to keep.
see: cv.erode, cv.dilate, cv.median, cv.contours

# cv.contours
> Finds things in a black and white picture and measures them.
A list, the largest first. Each is a dict: `x y w h` the box around it, `area` in pixels, `cx cy` the centre. The right outlet gives how many there are.

attr: min_area | 50 | smaller ones are left out
attr: max | 100 | at most so many
tip: The way there: `cv.threshold` or `cv.inrange`, then `cv.morph open`, then this.
tip: The centre of the largest: `get 0`, then `get cx` and `get cy`.
tip: White is a thing, black is not. Dark things on light paper need `@invert` in the threshold.
see: cv.threshold, cv.morph, cv.draw, get, cv.circles

# cv.circles
> Finds circles: drops, holes, coins.
Each is a dict with the centre `x y` and the radius `r`.

attr: min_r | 5 | the smallest radius, in pixels
attr: max_r | 0 | the largest radius; 0 means no limit
attr: dist | 20 | the smallest distance between two centres
tip: Give both radii when you know them. It is faster and finds fewer ghosts.
see: cv.contours, cv.lines, cv.draw

# cv.lines
> Finds straight lines.
Each comes as `x1 y1 x2 y2`. For the edge of a level, the needle of a meter, the tilt of a part.

attr: threshold | 50 | how many points a line has to have
attr: min_len | 30 | the shortest line, in pixels
attr: gap | 10 | the largest hole in a line
tip: The angle in degrees: `expr deg(atan2(y2 - y1, x2 - x1)) @in x1 y1 x2 y2`.
see: cv.canny, cv.circles, expr

# cv.corners
> Finds points that are easy to find again.
Corners and dots, as a list of `x y`. For following something from picture to picture.

attr: max | 50 | at most so many
attr: quality | 0.01 | how good a corner has to be, compared with the best one
attr: dist | 10 | the smallest distance between two, in pixels
see: cv.match, cv.flow, table

# cv.match
> Finds a small picture inside a large one.
Give the thing you look for to the right inlet, once. For every picture the place of the best fit comes out, with a score up to 1.

tip: It always finds a best place. Believe it only when the score is high, say above 0.8.
tip: It does not know other sizes or turned things.
see: cv.crop, cv.corners, get

# cv.qr
> Reads a QR code.
The text comes out when a code is in the picture, and nothing when there is none. The example shows the wiring; hold a code in front of a real camera to see it work.

tip: For samples with labels: `cv.qr`, `change`, and the name goes into the file.
see: camera, change, csv.write

# cv.diff
> What has moved since the last picture.
The left outlet is the difference as a picture, the right one a number from 0 to 1: how much has changed.

tip: A motion alarm: the right outlet into `>` with a small limit, then `led`.
see: cv.bgsub, cv.flow, cv.absdiff

# cv.absdiff
> The difference of two pictures.
Against a picture that you keep on the right inlet: a good part, the empty scene, the state at the start.

tip: Keep a reference picture with a `valve` in front of the right inlet: open it for one picture.
see: cv.diff, cv.bgsub, cv.threshold

# cv.bgsub
> Tells what moves from what stands still.
It learns the background by itself and follows slow changes of the light. White is what does not belong to it. The right outlet gives its share of the picture.

attr: history | 500 | how many pictures it remembers
attr: threshold | 16 | how different a pixel has to be
tip: It needs a few seconds to learn. A thing that stands still for long becomes background.
see: cv.diff, cv.contours, cv.absdiff

# cv.flow
> How fast the picture moves, and where to.
The mean motion as `dx dy` in pixels per picture. For drift, for a flow, for shaking.

tip: It is the mean over the **whole** picture. For a single thing cut it out with `cv.crop`, or follow it with `cv.contours`.
tip: Pixels a second: multiply by the pictures a second.
see: cv.diff, cv.corners, integ

# cv.stats
> Brightness and colour as numbers: the camera as a light sensor.
The left outlet is the mean brightness, 0 to 255. The right one is a dict with mean, minimum and maximum of blue, green and red. With a rectangle on the right inlet it looks only there.

msg: x y w h on the right inlet | the part to look at, for example from `video`
tip: The colour of a liquid over time: `video` to choose the place, `cv.stats`, `chart`.
tip: Switch the automatic exposure of the camera off, or it works against you.
see: cv.histogram, cv.coverage, video, chart

# cv.coverage
> How much of the picture is white, from 0 to 1.
After a threshold it is an area: how much is covered, wet, grown.

tip: Percent: `* 100`.
see: cv.threshold, cv.inrange, bar

# cv.histogram
> How many pixels have which brightness.
A list for each channel, from dark to bright. Two hills with a valley between them mean that a threshold will work.

attr: bins | 32 | into how many steps the brightness is divided
tip: For a gray picture take the only list with `get 0`, then `plot`.
see: cv.otsu, histogram, cv.stats

# cv.mask
> Keeps one part of a picture and makes the rest black.
The mask on the right inlet is a black and white picture. Where it is white, the picture stays.

see: cv.inrange, cv.crop, cv.threshold

# cv.blend
> Mixes two pictures.
arg: alpha | 0.5 | the share of the left picture; the rest is the right one
tip: Lay the found outlines over the camera picture.
see: cv.absdiff, cv.draw, cv.mask

# cv.draw
> Draws rectangles on a picture.
To see on the panel what has been found. The right inlet takes one rectangle `x y w h` or a list of them.

attr: color | red | `red`, `green`, `blue`, `yellow` or `white`
attr: thickness | 2 | the thickness of the line, in pixels
tip: `cv.contours` gives dicts; a line of Python makes rectangles of them, as in the example.
see: cv.contours, cv.text, video

# cv.text
> Writes text on a picture.
The number of a sample or the time, before you save it.

arg: text | | the words, in quotes if there are spaces
attr: x | 10 | the left end of the text
attr: y | 30 | its base line, from the top
attr: color | white | `red`, `green`, `blue`, `yellow` or `white`
attr: scale | 1 | the size
see: cv.draw, image.save, video
