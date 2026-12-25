# Drivers

The code is in `src/drivers/`, and the network protocols on top of the network card are in `src/net/net.c`.

## Virtio

The display, the keyboard, the tablet and the network card are all virtio devices. The board has 32 slots for them, 512 bytes apart from 0x0a000000. Which slot a device ends up in depends on the order of QEMU's flags, so each driver looks through all of them.

Driver and device share a queue in memory. The driver writes where a buffer is, tells the device, and the device writes down when it's done. QEMU's board uses the first version of the protocol unless you ask for the second, and there the driver gives the queue's page number and the layout is fixed.

None of them uses interrupts. The desktop looks for input every 10 ms, and a thread looks for packets on every tick. That costs up to 10 ms, which nobody sees, and it saves a handler and a lock for every device.

## Display

The kernel draws into plain memory, and `virtio_gpu.c` tells the device where that is and then "copy this" and "show it" for every frame. The pixel format has to match what `fb_putpixel` stores. When it didn't, the whole desktop had the wrong colours (see [the desktop](../08-graphics-gui/README.md)).

## Network

The driver only accepts one feature, the one that says what the card's address is. With the others the header in front of a frame gets longer and one frame can be spread over several buffers.

`net.c` knows Ethernet, ARP, IPv4 and the two messages of ping. The kernel is 10.0.2.15 and sends everything through 10.0.2.2, which is how QEMU sets up its network.

It used to look for packets only while it was waiting for the answer to its own ping, so nobody could ping it. Now there's a thread that does nothing else. `make check` pings it from outside.

Every length in a received frame is checked before it's used, because whoever sent it could have written anything there. A frame that doesn't add up is dropped.

## Clock and serial port

The clock chip returns the seconds since 1970. `make run` starts QEMU with `-rtc base=localtime`, so the time is yours. Without it you get UTC.

The serial port holds 16 characters. The driver moves them into 256 of its own, so a line pasted while a program runs isn't lost.
