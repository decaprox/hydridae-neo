# dict
> Keeps named values together: a record.
Volts, amps and the name of the sample in one message, and nobody has to remember which came third. A dict becomes a row in `csv.write`, and JSON in MQTT and HTTP.

arg: key value … | | what is in it at the start
msg: bang | send the dict
msg: set key value | change one entry and send the dict
msg: remove key | take one out and send the dict
msg: get key | send one value out of the middle outlet; if it is not there, the key goes to the right one
msg: clear | empty it
msg: a dict | take this one instead and send it
tip: The right inlet takes a new dict without sending it.
tip: `dict` remembers. The nodes `dict.set`, `dict.remove` and so on do not: they change the dict that passes through.
see: dict.from, dict.get, csv.write, mqtt.pub

# dict.from
> Makes a dict from a list.
Either from `volts 1.5 amps 0.2`, or from the names on the right inlet and the values on the left. The second way turns the bare numbers of an instrument into a record.

tip: The names once at the start with a `loadbang`, then only values.
see: dict, pack, dict.pairs

# dict.get
> One value out of a dict.
If the key is not there, the key itself comes out of the right outlet.

arg: key | | the name; also the right inlet. A list of names goes down into dicts inside dicts
see: get, dict.has, route

# dict.has
> Is this key in the dict?
arg: key | | the name; also the right inlet
see: dict.get, dict.keys, &&

# dict.keys
> The names in a dict, as a list.
tip: The keys come in the order of the alphabet, not in the order in which you put them in.
see: dict.values, dict.pairs, iter

# dict.values
> The values of a dict, as a list.
In the order of the keys, so they match `dict.keys`.

see: dict.keys, dict.pairs

# dict.pairs
> The entries as a list of `key value` pairs.
Through `iter` you get one pair after another, and a `route` can sort them.

see: dict.from, iter, route

# dict.len
> How many entries a dict has.
see: dict.keys, list.len

# dict.merge
> Puts one dict over another.
The result has the entries of both. Where both have the same key, the right one wins. For defaults on the left and changes on the right.

tip: The readings of two instruments in one row: `dict.merge`, then `csv.write`.
see: dict.set, dict

# dict.remove
> A dict without some entries.
arg: key | | the name to leave out, or a list of names on the right inlet
see: dict.set, dict.get

# dict.set
> A dict with one more entry, or with a new value for an old one.
Adds a note to a record that passes by, for example the name of the sample.

arg: key | | the name
arg: value | | the value; also the right inlet
see: dict, dict.merge, dict.remove
