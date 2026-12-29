# loadbang
> Sends one bang when the patch starts.
Everything that must happen once at the beginning hangs on it: a start value for a slider, a setting for an instrument, the opening of a file. A box that you have just created counts as started too, so you see its effect at once.

msg: anything | send the bang again
tip: The order of several `loadbang` boxes is not a promise. When the order matters, take one and fan it out with a `trigger`.
tip: A widget with `@persist` keeps its value by itself, no `loadbang` is needed.
see: trigger, message, bang, metro

# bang
> Turns anything into a bang.
Use it when only the moment matters and not what came: a list from an instrument starts the next step, a number restarts a `delay`.

tip: `trigger b` does the same, and gives several outlets in a known order.
see: trigger, button, loadbang

# print
> Writes what comes in to the log.
The first tool when a patch does something you did not expect: hang a `print` on the wire and look at the log in the editor. The same lines appear in the terminal with `hyd run`.

arg: prefix | print | a word before every line, so that you can tell one `print` from another
tip: The log shows what kind of value it is: `1` is a whole number, `1.0` a number with a point, `"1"` a text, `[1.0 2.0]` an array.
tip: For values that come fast use a `display` or a `textlog`: they do not flood the log.
see: display, textlog, csv.write

# csv.write
> Adds rows to a CSV file: the data logger.
Each message is a row and is on the disk at once, so a power cut loses nothing that was measured before it. Make the row with `pack`, or send a dict and let its keys choose the columns.

The file lies on the computer where the engine runs, not where the editor is.

arg: path | | the file; a path without `/` at the beginning is counted from the engine's folder
attr: header | | names of the columns, with commas: `@header time,volts`. Written once, to a new or empty file
attr: sep | , | what stands between the cells: a comma, `;` or `tab`
msg: a list | one row
msg: a dict | one row, each value in the column with the name of its key
msg: a list of lists, a list of dicts, a dict of arrays | many rows
msg: open path | write to another file from now on
msg: close | let go of the file
msg: clear | empty the file: **what was in it is lost**
tip: It never writes over old data. Start the patch again, and it goes on at the end of the same file.
tip: A spreadsheet that takes a comma for a decimal point wants `@sep ;`.
see: csv.read, pack, metro, dict, print

# csv.read
> Reads a CSV file: old measurements, a list of setpoints, a calibration table.
A bang reads the file and sends all of it as one message. Choose with `@as` the form that suits what comes next: columns for a `plot`, rows for an `iter`.

arg: path | | the file; a path without `/` at the beginning is counted from the engine's folder
attr: as | rows | `rows`: a list of rows. `array`: an array for each column. `dict`: name of the column and its array. `records`: a dict for each row
attr: sep | found out | what stands between the cells: a comma, `;` or `tab`
attr: header | found out | 1 if the first row has names, 0 if it has data already
msg: bang, load | read the file (again)
msg: a path, open path | read another file
msg: as rows, as dict … | change the form
tip: One column into a plot: `csv.read data.csv @as dict`, `get volts`, `plot`.
tip: Rows one after another: `@as rows`, then `iter`.
see: csv.write, get, iter, plot, gen.waveform
