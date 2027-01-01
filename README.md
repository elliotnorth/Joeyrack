# JoeyRack

We're building a shared lab that can move between houses. The goal is to plug in power and one Ethernet cable at the new place, open the same bookmarks and get back to work. Nobody should have to change their router settings to host the rack.

[The rack](#the-rack) &nbsp;·&nbsp; [Remote access](#remote-access) &nbsp;·&nbsp; [Team workspace](#team-workspace) &nbsp;·&nbsp; [Build checklist](#build-checklist)

## The rack

We have a Juniper EX3400 and we've used WireGuard to reach our shared files. We're planning to put four mini PCs behind the switch, with OPNsense on separate hardware.

```text
                  House uplink
                       │
                    OPNsense
                       │
                Juniper EX3400
                       │
      ┌──────────┬─────┴──────┬────────────┐
     01         02           03           04
    Core     Workspace   Development   Operations
```

| Node | Planned services |
| :--- | :--- |
| **01** &nbsp; Core | Private DNS, automation and the primary NetBird routing peer |
| **02** &nbsp; Workspace | prodject, PostgreSQL and a standby routing peer in its own container |
| **03** &nbsp; Development | Staging, trusted builds and private previews |
| **04** &nbsp; Operations | Monitoring, restore tests and the occasional game server or competition scoreboard |

We'll use unprivileged LXC containers on Proxmox. No VMs. Staging gets its own machine, database and storage so we can reboot a build server without kicking anyone out of a document.

## Remote access

**Browser.** Editing a document shouldn't require a VPN. We plan to give the HTTPS gateway access to prodject only. Signing in there won't give anyone a path to the switch or the Proxmox consoles.

**NetBird.** Enrolled devices will get access to specific services, like a staging site or SSH on a development host. We'll run management and relay services outside the rack so the routing peers can connect out from either house. Peers connect directly when they can.

If the first routing peer goes down, the second can take over. They still share a switch and an uplink.

## Team workspace

We're building **prodject** as a G Suite replacement. For the first trial, we'll use it to write the release notes for the version we're testing.

A developer picks up a GitHub issue and works on it in Acid, our terminal. The team edits the notes in a shared folder and links them to the pull request. We'll start with links. Later we'd like to show review requests, build results and releases in prodject, limited to what each person can already see on GitHub.

A merge won't restart the workspace. We'll test the reviewed build in staging with disposable data, then promote that same build by hand.

## Build checklist

- [ ] Switch uplinks and test both routing peers. Check an allowed service, a denied service and a revoked device on each path.
- [ ] Test browser sign-in privately. A signed-out visitor can't read a document, and a member can't reach management through the gateway.
- [ ] Disconnect one of two editors mid-edit. Both changes should survive or the editor should flag a conflict. Check the exported document and attachment outside prodject.
- [ ] Try a link from an unrelated account. Revoke an editor's access with the tab open. Check that search hides private GitHub issue titles from other members.
- [ ] Restore PostgreSQL and the application volume together from local backup. Verify a task, an upload and the sharing permissions in isolation.
- [ ] Roll back a staging upgrade and reopen the same work with the previous build.
- [ ] Copy one shared folder. Compare files and permissions before switching anyone over. Keep the original available during the trial.
