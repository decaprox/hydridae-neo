# metro
> Repeats a bang at a steady interval: the clock of most patches.
Start it with a `toggle` on the left inlet, or give it `@autostart` so that it runs as soon as the patch does. The first bang comes at once, the next ones follow the interval.

Everything that has to happen again and again hangs on a `metro`: asking an instrument for a reading, taking a sample, writing a row to a file.

arg: interval-ms | 1000 | time between two bangs, in milliseconds; at least 0.1
attr: autostart | off | start with the patch, without a switch
msg: bang, start, any number but 0 | start, or start again from now
msg: stop, 0 | stop
msg: a number on the right inlet | a new interval, from the next bang on
tip: The ticks do not drift: each is counted from the planned time of the previous one. If the computer was busy and a tick is late, missed ticks are skipped, not sent in a bunch.
tip: Ask an instrument no faster than it can answer. A multimeter that needs 200 ms for a reading wants a `metro` of 250 or more.
see: delay, counter, gen.sin, line, toggle

# delay
> Holds a bang back for some time.
A bang on the left starts the wait, and one bang comes out when the time is over. A new bang before that starts the wait again, so `delay` also answers the question "has nothing happened for two seconds?": connect the events to it, and it fires when they stop.

arg: time-ms | 0 | how long to wait, in milliseconds
msg: bang | start waiting, from zero if it was waiting already
msg: a number | set the time and start waiting
msg: stop | forget the bang that is on its way
tip: It delays a bang, not a value. To delay a value, keep it in a `float` and let the late bang send it.
tip: The patch does not stand still while `delay` waits. Everything else goes on.
see: metro, line, trigger, float
