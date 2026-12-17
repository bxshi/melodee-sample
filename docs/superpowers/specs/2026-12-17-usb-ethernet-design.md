# USB Ethernet on the MPC

Status: approved by Kerem 2026-12-17, with a PIN on the web page and the page open to the whole network.

## Why

Tethering gives the MPC a computer's internet. The next step is internet without a computer: a USB Ethernet adapter, with a
network cable or a small travel router that joins the Wi-Fi.

## What was read

On the MPC (firmware 1.3.0.12, 2026-12-17, read only, no adapter attached):

- Modules on the root file system: `r8152`, `asix`, `ax88179_178a`, `cdc_ncm`, `cdc_ether`, `smsc95xx` and others. The 1.4
  kernel config has the same main ones as modules; on 1.4 nothing has been tried.
- `/lib/firmware/rtl_nic` is missing. `r8152` names patch files there for some chips.
- `connmand` runs, its settings have `[Wired] Enable=true`, and `/etc/resolv.conf` names its resolver on localhost. It should
  ask for an address, add the route and answer names by itself. Not seen yet.
- `50-usb-gadget.network` matches `usb*`: address 192.168.155.1 and a DHCP server. Linux names some adapters `usb0` or `usb1`
  (those with a locally made hardware address), so such an adapter would get this set-up instead of asking for an address.
- SSH listens on 192.168.155.1 only.

Measured there the same day, an adapter with a Realtek chip (`r8152`) and its cable in a powered hub:

- connman took it with nothing set: online 2 seconds after the kernel named it, with an IPv4 and an IPv6 address, the default
  route and its resolver. `github.com` was found and a page fetched over HTTPS. No audio dropouts.
- The interface is `enu1u2` (the hub's port), networkd leaves it unmanaged. No `usb*` name was seen.
- It worked with no `rtl_nic` files. The kernel's messages were not kept, so whether it asked for one is not known.
- Pulled out, the interface is gone from `/sys/class/net` within the script's 2 seconds.
- The first try restarted the MPC: a bug in the 1.3 kernel that any listing of the network's interfaces can set off while the
  port is a host. The gadget's `usb0` is now taken out before the switch and made again after it
  (`gadget_take_network_out()` in `base/src/drivers/usb_gadget.h`).

In Melodee:

- `UsbLease::need()` answers no without a computer's lease, so a module fetch that failed is not tried again.
- `UsbLease::may_ask()` refuses every address outside the USB-C range, so the web page refuses a computer on the network.
- SYSTEM shows the adapter's product name under DEVICES, but nothing about its connection.

## Goals

- USB HOST On, adapter in a powered hub: the MPC is online with no settings to fill in.
- SYSTEM says whether it is online, and at which address.
- Get more and the Modules tab use it as they use tethering.

## Not in it

Wi-Fi dongles, fixed addresses, internet over the adapter and the computer cable at once, file sharing or SSH over the
adapter, phones on a cable.

## Approaches

1. **Stock connman does the network; Melodee reads its state (proposed).** Least code, and the firmware's own way. Needs the
   test below to confirm it.
2. Melodee asks for the lease itself, as `UsbLease` does on `usb0`. Full control, but a second DHCP client beside connman.
3. systemd-networkd does it, with a file of ours in `/run`. Also has to be kept apart from connman.

If the test shows connman does not take the adapter, 2 is the fallback.

## Design

- **Test first.** A script on the MPC logs to `/data` for a fixed time with USB HOST On, then puts the port back, because SSH is
  gone meanwhile. It records the interface's name, driver, connman's state, address, route, a name lookup and a fetch, and the
  audio dropout count. No app code until it passes.
- **State.** A small reader finds the Ethernet interface that is not the gadget and has a USB device behind it, and publishes
  None, No cable, Connecting, or Online with its address. It runs off the audio and MIDI threads.
- **SYSTEM.** A row NETWORK under DEVICES: `No adapter`, `No cable`, `Connecting`, or the address. Eight rows of 18 px fill the
  picture today, so the nine become 16 px. Push opens the NETWORK page: the address, `melodee.local`, the PIN in large
  digits, and B3 NEW PIN.
- **Fetches.** The manager's network hook says yes while the adapter is online; otherwise it asks the computer's lease as now.
  No name servers are set for an adapter: the system's resolver is used.
- **Web page on the network.** Open to every device on the network whenever the adapter is online; no switch. Kerem:
  "make the page available to the entire network since pin code auth will be available".
- **PIN.** Six random digits, made at each start of Melodee and by NEW PIN, kept in memory only. Entering it signs that browser
  in with a random session cookie until Melodee stops or NEW PIN. Five wrong PINs, from anyone, stop new sign-ins for 60
  seconds; browsers signed in carry on. While the port is a USB host, or an adapter is online, every request but the MPC's own
  needs it, whatever its address. The computer on the USB-C cable needs no PIN, as now.
- **Screen Mirror** (firmware 1.4, port 8090) answers any network today. It gets the same rule and takes the same cookie.
- **melodee.local** is answered on one interface only, the first. It must be the one with a cable.
- **Limit.** The page is plain HTTP: someone able to read the network's traffic can read the PIN and the cookie.
- **Adapters named `usb*`.** Where the test or a report shows one, networkd is told to leave that interface alone. Not built
  before it is seen.

## Tests

Host tests for the state reader over a made-up `/sys` tree, the fetch hook's choice, the PIN (wrong, locked, renewed) and every
route refused without it. On the MPC: plug, unplug, no cable, USB HOST Off again, sign in from a phone, one module installed.

## Needed

An adapter and a powered hub for the test on the MPC.
