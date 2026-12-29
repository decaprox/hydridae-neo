# In the laboratory

The engine can stand next to the instruments, on a small computer without a screen, while you work from your desk.

## An engine that starts by itself

There is a Debian package for the engine, for a Raspberry Pi too. Make it with the preset for your machine, as [internals, section 7](../internals/01-architecture.md) says, and install it. It starts `hyd serve` with the system. On Debian trixie (Raspberry Pi OS) the package has no `py` node, because Python there is older than 3.14.

- Patches are in `/var/lib/hydridae`.
- Options are in `/etc/default/hydridae`. Set `HYD_PATCH` to the patch to load at the start. Then:

  ```bash
  sudo systemctl restart hydridae
  ```

- The log:

  ```bash
  journalctl -u hydridae -f
  ```

The service runs as root unless you set another user in `HYD_USER`. A user of its own is better: add it to the groups of the devices it needs, `dialout` for serial ports, `gpio`, `video`.

```bash
sudo usermod -aG dialout,video lab
```

## Connect from another computer

By default `hyd serve` listens only to its own computer. To let others in, give an address and a token:

```bash
HYD_TOKEN=choose-a-long-one hyd serve --listen 0.0.0.0:7477
```

and at your desk:

```bash
HYD_TOKEN=choose-a-long-one hy-editor 192.168.1.10:7477
```

The Debian package makes a token when it is installed and keeps it in `/etc/hydridae/token`.

## Security

**Who can edit a patch can run any program on the engine's computer**, through `py`. So:

- Do not open the port to the internet, and do not listen to the network without a token.
- The connection is **not encrypted**. Whoever can listen to the network sees the token and the data. In a network you do not trust, use an SSH tunnel and leave the engine on `127.0.0.1`:

  ```bash
  ssh -L 7477:127.0.0.1:7477 lab@192.168.1.10
  ```

- Open patches only from people you trust. A patch works as soon as it is loaded.

## After a power cut

The engine keeps its session: the open patch with unsaved changes, and its path. After a restart of the **service** the controls show their former values, but nothing is sent to the instruments. After a restart of the **computer** they start from their initial values.

What starts by itself is what the patch says: `loadbang` and `@autostart`. Before you put `@autostart` on something that heats or moves, think of the night when the power comes back.

## Safety

Hydridae is not a safety device. Limits that protect people and equipment belong into the hardware: a current limit, a fuse, an end switch, a thermal cut-out. In the patch, add `clip` before every output as a second line:

```hyd
[number] → [clip 0 5] → [display @unit V]
```

## Long measurements

- `csv.write` puts every row on the disk at once.
- `chart` keeps its data in memory only. Record what you need with `csv.write`.
- `hyd run patch.hyp --duration 3600` runs a patch for an hour without the network and stops.
- For timing better than about a millisecond, let a board do it. With a real-time kernel the engine uses real-time scheduling by itself.
