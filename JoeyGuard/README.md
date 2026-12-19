# JoeyGuard

JoeyGuard is the Go client we use to get to our Team site. We used to call it JoeyRack Connect.

When you start JoeyGuard, it opens a local tab in your browser. Load your approved `JoeyRack.conf` there and flip the switch on. Once JoeyGuard verifies the site, click `Open Joey`. Keep your `JoeyRack.conf` private.

Only traffic to Team goes through WireGuard inside JoeyGuard. It doesn't change your computer's routes or DNS settings, so your other apps keep using their usual connection.

## Building your own copy

The code here isn't set up for our network. It has example addresses and doesn't include our CA certificate or the server code.

Start in `JoeyGuard/` with Go 1.27.3. Run `go test ./...` before changing the example addresses. The tests use those addresses to connect two temporary WireGuard peers on the same computer.

For your own network, change `endpoint`, `endpointPort`, `team`, `peerIP` and `memberPrefix` in your local copy of `site.go`. You'll need a compatible Team server. Put your CA's public certificate next to the executable as `team-ca.pem`. Never put the private key there.

```sh
go build -o joeyguard .
./joeyguard
```
