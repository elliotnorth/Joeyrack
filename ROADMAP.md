# Rack build plan

## What runs where

We're planning to run Proxmox on four mini PCs, with a separate OPNsense router and the EX3400. We'll run the services in unprivileged LXC containers where possible. We don't plan to run any VMs.

| Mini PC | What we'd use it for |
| --- | --- |
| Core | Private DNS, automation and the primary NetBird routing peer |
| Workspace | prodject and its data, plus a standby routing peer in its own container |
| Development | A separate copy of prodject for staging, trusted builds and private previews |
| Operations | Monitoring, local recovery tests and the occasional game server or competition scoreboard |

We want to be able to reboot the development machine halfway through a build without kicking someone out of a document. That's why staging gets its own machine, database and storage.

A second routing peer gives us another way into the rack. It won't bring back a document if the disk holding it dies.

## Connecting from home

We plan to host NetBird's management and relay services outside the rack. The routing peers will connect out from whichever network we're plugged into. When a direct connection works, the traffic won't need to go through the relay.

We'll start with one device and one private service. We'll check that the device can reach that service but not the one next to it. Then we'll take the primary peer offline, repeat both checks through the standby and try a different internet connection. After we revoke the device, neither path should let it back in.

For browser access we'll start with a test account and a copy of prodject. The web gateway should reach just the workspace. We'll test that a signed-out visitor can't read a document and that even a signed-in member can't use the gateway to reach the management network. Until that works, the pilot stays private.

## Our first project

We'll pick a GitHub issue, write the release notes in prodject and link them to the pull request. A developer can work on the checkout in Acid, our terminal. The rest of the group should be able to review the notes without setting up a development environment.

Links are enough to start. Later we'd like to see our own review requests, build results and releases in prodject. We'll test with two people who have access to different repositories. Even a private issue title shouldn't show up in the wrong person's search results.

Issues and pull requests stay on GitHub. We'll test a reviewed build in staging with data we can throw away, then promote that same build by hand. Merging a pull request won't update the workspace while people are using it.

## Before we trust it with our work

- [ ] Have two people edit the same document. Disconnect one of them and reconnect. Both edits should survive, or the editor should flag a conflict instead of silently overwriting one.
- [ ] Give a third person the link without sharing the document. They shouldn't be able to open it. Revoke one editor's access and try again from the tab they already had open.
- [ ] Export the notes and open them outside prodject. Check the formatting and the attachment.
- [ ] Restore the database and application volume together into a separate local instance. Open an upload, find a task and check the sharing permissions again.
- [ ] Try an upgrade that we can roll back in staging. Check that the previous build still opens the matching copy of our work.

We'll start with one shared folder and compare the files and permissions before switching anyone over. The original stays available while we test.

[Back to JoeyRack](./README.md)
