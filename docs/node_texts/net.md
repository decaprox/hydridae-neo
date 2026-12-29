# http.request
> Asks a web service, or sends data to one.
A bang fetches the address. JSON comes back as a dict or a list, ready for `get`. The right outlet gives the status: 200 is good, 404 is not found.

arg: url | | the address, with `http://`
attr: method | GET, or POST with data | `GET`, `POST`, `PUT`, `DELETE`
attr: timeout | 10 | seconds to wait
msg: bang | ask the address
msg: an address | go there from now on, and ask
msg: any other value | send it as JSON
tip: The patch goes on while it waits. The answer comes when it comes.
see: http.server, get, ws.client, metro

# http.server
> Makes the patch answer web requests.
Any program that can open an address can read your measurement: a browser, a script, a phone. GET answers with the last value on the inlet. What others send with POST or PUT comes out.

arg: port | | the port, for example 8080
attr: bind | 0.0.0.0 | who may connect: `0.0.0.0` everybody on the network, `127.0.0.1` only this computer
msg: any value | what the next GET gets
tip: There is no password. On a network with strangers use `@bind 127.0.0.1`.
tip: Try it: `curl http://localhost:8080/`.
see: http.request, mqtt.pub, dict

# ws.client
> Talks to a WebSocket server: messages both ways, at once.
For services that send by themselves without being asked. JSON becomes a dict or a list. A lost connection comes back by itself.

arg: url | | the address, with `ws://` or `wss://`
msg: any value | send it: text as it is, dicts and lists as JSON
see: http.request, mqtt.sub, get

# mqtt.sub
> Listens to an MQTT topic: sensors in the house, other patches.
Payloads in JSON become numbers, lists and dicts. The middle outlet says which topic it was, which matters when you listen to many.

arg: topic | | the topic; `+` stands for one level, `#` for everything below: `lab/#`
attr: broker | localhost:1883 | the address of the broker
attr: qos | 0 | 0, 1 or 2: how surely a message arrives
attr: user | | the name; the password comes from the environment variable `HYD_MQTT_PASSWORD`, never from the patch
tip: The topic leaves first, then the value. So `pack` or a cold inlet has the topic already.
see: mqtt.pub, route, get, chart

# mqtt.pub
> Publishes values to an MQTT topic.
Numbers, lists and dicts go out as JSON, text as it is.

arg: topic | | the topic; also the right inlet
attr: retain | off | the broker keeps the last value and gives it to everyone who comes later
attr: broker | localhost:1883 | the address of the broker
attr: qos | 0 | 0, 1 or 2: how surely a message arrives
attr: user | | the name; the password comes from the environment variable `HYD_MQTT_PASSWORD`
tip: For states ("door open") use `@retain`; for events do not.
see: mqtt.sub, dict, change

# osc.recv
> Receives OSC over the network.
OSC is what TouchOSC on a phone, many boards with Wi-Fi and music programs speak. A message comes as a list that begins with its address: `/level 0.5`.

arg: port | | the UDP port
attr: bind | 0.0.0.0 | which address to listen on; `127.0.0.1` hears only this computer
tip: `route /level /start` sorts by the address.
see: osc.send, route, mdns.advertise

# osc.send
> Sends OSC over the network.
A list with the address first: `/level 0.5`.

arg: host | | the name or number of the other computer
arg: port | | its UDP port
msg: a list | send it
msg: host:port on the right inlet | another target
tip: UDP does not say whether anyone is listening. If nothing arrives, check the port and the firewall.
see: osc.recv, pack, line

# mdns.browse
> Finds services on the local network.
Devices with mDNS announce themselves, and you need no list of addresses. Each one found gives a dict with name, host, port and addresses. The right outlet names those that have gone.

arg: service-type | | what to look for: `_osc._udp`, `_http._tcp`
see: mdns.advertise, osc.send, get

# mdns.advertise
> Tells the local network that your patch is here.
Boards and phones then find the engine by name, and an address that changes breaks nothing.

arg: service-type | | `_osc._udp`, `_http._tcp`
arg: instance-name | | the name that others see
arg: port | | the port where the patch listens
arg: key=value… | | small facts for those who read them
tip: It only announces. A node such as `osc.recv` or `http.server` has to listen on the port.
see: mdns.browse, osc.recv, http.server
