# Fleet bring-up: the order things happen across devices

The **cross-device sequence** for taking a set of blank cards to a working vehicle. Per-device
detail lives elsewhere and is not repeated here:

- [host-setup.md](host-setup.md) -- the coordinator (Pi 4B)
- [campod.md](campod.md) -- a campod (Zero 2 W); [blackfly.md](blackfly.md) -- the blackfly pod
- [deployment-model.md](deployment-model.md) -- what provision and deploy each do

## The governing rule: software first, then connect

Each device is brought to a working software state **independently, over WiFi**, before any
of them are wired to each other. Only then are the gadget network, cameras and sensors
connected, and only then is the whole thing powered from the vehicle's 5 V rail.

The reason is diagnostic rather than technical: a device that is already known-good over WiFi
turns "the gadget link does not work" into a question about the link. If both halves are new
at once, every failure has two candidate causes and no way to separate them. The same logic
applies to the camera and the accelerometers.

It also means **the network used to install software is not the network used in flight.**
WiFi is bring-up infrastructure. The USB gadget net is the flight-time path, and it is
brought up against devices that already work.

## The order

1. **Flash** each card with its role's image, identity injected at flash time:
   dotfiles-symm [`pi-image/provision/README.md`](https://github.com/symmatree/dotfiles-symm/blob/main/pi-image/provision/README.md).
   cloud-init applies it on the first boot and the unit joins WiFi. Done when every unit
   answers SSH by key and `cat /etc/fleet-image` reports the image it was flashed from.
2. **Provision** each device over WiFi with fleet-control, `POST /nodes/<node>/provision`
   (`site.yaml`), the coordinator first: until both ends are provisioned there is no gadget
   network.
3. **Reboot** each one, `POST /nodes/<node>/reboot`. That applies the udev rules, module loads
   and gadget link provision wrote, and restores read-only `/usr`.
4. **Connect** the gadget network, cameras and sensors, each against devices that already
   work. Checking the link: [coordinator-network.md](coordinator-network.md#checking-it).
5. **Go closed** once the gadget link is verified: `coord radio closed` on each pod
   ([coordinator-network.md](coordinator-network.md#closed-network-as-the-operating-state)).
6. **Run a bench cycle** to see every device ready and capturing:
   [campod.md](campod.md), "Running it".

After this, a change reaches a device by a converge, `POST /nodes/<node>/converge`.
