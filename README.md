# JoeyRack

We're a group building a portable network rack so we can all share a lab on our own hardware. If we move the rack from one person's house to another, we want to plug it in and have everyone connect from home the same way they did before. We don't want to have to change anyone's router settings every time we move it.

We already have a Juniper EX3400 switch and we've set up WireGuard and shared file storage. We use [JoeyGuard](./JoeyGuard/) to get to our Team site. We're also working on [JoeyRack](./JoeyRack/), a desktop app to keep track of what's plugged into each port on the switch and see which virtual machines were running when we last checked.

Next we're planning to buy a few more micro PCs to build a Proxmox cluster and set up OPNsense as the router for the rack.
