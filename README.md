# JoeyRack

We're building a portable network rack so we can share a lab on our own hardware. If we move it from one person's house to another, we want to plug it in and have everyone connect from home the same way they did before. We don't want to change anyone's router settings every time we move it.

## What's here

We have a Juniper EX3400 switch and we've set up WireGuard and shared file storage. This repo holds the two apps we started with.

[JoeyGuard](./JoeyGuard/) is our Go client for the Team site. Only traffic to Team goes through its WireGuard tunnel. The rest of your apps keep using their usual connection.

[JoeyRack desktop](./JoeyRack/) is a Qt app for mapping out the rack. We can label switch ports and record both ends of a cable even with the switch unplugged. We can also compare saved snapshots. If something shows up as running, that means it was running the last time we checked.

## What we're planning

If someone wants to fix a typo in our project notes, they shouldn't have to install a VPN. Being able to edit those notes shouldn't let them configure the switch either.

```text
Browser          -> authenticated web gateway -> prodject
Enrolled device  -> NetBird access policy     -> permitted private service
```

We're building prodject as a G Suite replacement. We want to use it to write the release notes for the very build we're testing. We'll keep using Files while we try it out.

GitHub stays in charge of who can see a repository. Joining the workspace won't give anyone access to private code.

[How we're planning to build and test the rack](./ROADMAP.md)
