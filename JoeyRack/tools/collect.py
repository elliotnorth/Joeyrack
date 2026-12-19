"""Read-only rack snapshots. Inject run(command) for an alternate transport."""
from datetime import datetime, timezone
import ipaddress
import json
import re
import subprocess
import sys


def _integer(value):
    if isinstance(value, str) and value.isascii() and value.isdecimal():
        value = int(value)
    if type(value) is int and 0 <= value < 2**63:
        return value
    return None


def _text(value, default=None):
    if isinstance(value, str) and value and value.isprintable() and len(value) <= 255:
        return value
    if default is not None:
        return default
    raise ValueError('invalid label')


def _flag(value):
    if value in (0, '0', 1, '1'):
        return value in (1, '1')
    return None


def _pve(run):
    status = json.loads(run('pvesh get /cluster/status --output-format json'))
    resources = json.loads(run('pvesh get /cluster/resources --output-format json'))
    for rows in (status, resources):
        if not isinstance(rows, list) or not rows or not all(
                isinstance(r, dict) and isinstance(r.get('type'), str) for r in rows):
            raise ValueError('invalid resource list')
    cluster = next((s for s in status if s['type'] == 'cluster'), {})
    online = {_text(s.get('name')): _flag(s.get('online'))
              for s in status if s['type'] == 'node'}
    nodes, guests, pools = [], [], []
    for row in resources:
        typ = row['type']
        if typ not in ('node', 'storage', 'lxc', 'qemu'):
            continue
        node = _text(row.get('node'))
        if typ == 'node':
            active = online.get(node)
            if active is None:
                if row.get('status') not in ('online', 'offline'):
                    raise ValueError('unknown node status')
                active = row['status'] == 'online'
            if not active:
                nodes.append(dict(name=node, online=False, cpu=None))
                continue
            fraction = row.get('cpu')
            cpu = None
            if type(fraction) in (int, float) and 0 <= fraction <= 1:
                cpu = fraction * 100
            item = dict(name=node, online=active, cpu=cpu)
            for key in ('mem', 'maxmem', 'uptime', 'maxcpu'):
                value = _integer(row.get(key))
                if value is not None and (value or key in ('mem', 'uptime')):
                    item['cores' if key == 'maxcpu' else key] = value
            nodes.append(item)
        elif typ in ('lxc', 'qemu') and row.get('template', 0) in (0, '0', None):
            vmid = _integer(row.get('vmid'))
            if vmid:
                guests.append(dict(id=vmid, name=_text(row.get('name'), ''), node=node, type=typ,
                                   state=_text(row.get('status'), 'unknown')))
        elif typ == 'storage':
            used, total = _integer(row.get('disk')), _integer(row.get('maxdisk'))
            if total and used is not None:
                pools.append(dict(name=_text(row.get('storage')), node=node, used=used,
                                  total=total, state=_text(row.get('status'), 'unknown')))
    if not nodes:
        raise ValueError('no nodes')
    return dict(cluster=_text(cluster.get('name'), ''), quorate=_flag(cluster.get('quorate')),
                nodes=nodes, guests=guests, pools=pools)


# Only Ethernet driver names; never forward descriptions or raw media text.
_NIC = re.compile(r'(?:igc|igb|em|ix|ixl|ixv|ice|re|bge|bce|bnxt|bxe|cxgbe|'
                  r'cxl|mce|mlxen|aq|aue|axge|ue|alc|ale|vge|msk|vr|rl|nfe|fxp)[0-9]+')


def _opn(run):
    raw = run('/usr/local/sbin/opnsense-version -v').strip()
    version = re.match(r'(?:OPNsense[- ])?([0-9]+\.[0-9]+[A-Za-z0-9._+-]*)(?=\s|$)', raw)
    if not version:
        raise ValueError('missing version')
    ports = []
    blocks = re.split(r'(?m)^(\S+?):[ \t]*flags=', run('/sbin/ifconfig -a'))
    for name, body in zip(blocks[1::2], blocks[2::2]):
        if not _NIC.fullmatch(name):
            continue
        media = re.search(r'(?m)^[ \t]*media:[ \t]*Ethernet\b(.*)', body)
        status = re.search(r'(?m)^[ \t]*status:[ \t]*(.*)', body)
        if not (media or status):
            continue
        state = status.group(1).strip().lower() if status else ''
        link = {'active': 'up', 'no carrier': 'down', 'inactive': 'down'}.get(state, 'unknown')
        speed = media and re.search(r'\b[0-9]+(?:\.[0-9]+)?[GMT]?base[\w-]*', media[1], re.I)
        ports.append(dict(name=name, link=link, speed=speed[0] if speed else ''))
    if not ports:
        raise ValueError('no physical interfaces')
    return dict(version=version[1], ports=ports)


def _junos(run, count):
    ports = {f'ge-0/0/{i}': dict(name=f'ge-0/0/{i}', link='unknown', poe='unknown', watts=None)
             for i in range(count)}
    for line in run('show interfaces terse | no-more').splitlines():
        fields = line.split()
        if len(fields) >= 3 and fields[0] in ports and fields[2] in ('up', 'down'):
            ports[fields[0]]['link'] = fields[2]
    for line in run('show poe interface | no-more').splitlines():
        fields = line.lower().split()
        if len(fields) < 3 or fields[0] not in ports:
            continue
        port = ports[fields[0]]
        if fields[1] == 'disabled':
            port['poe'] = 'disabled'
        elif fields[1] == 'enabled' and fields[2] in ('on', 'off', 'fault'):
            port['poe'] = fields[2]
        # The value before priority is the allocation, not the measured draw.
        draw = re.search(r'\b(?:low|high|critical)\s+([0-9]{1,3}(?:\.[0-9]+)?)\s*w\b', line, re.I)
        if draw:
            port['watts'] = float(draw[1])
    if all(port['link'] == port['poe'] == 'unknown' for port in ports.values()):
        raise ValueError('no matching switch ports')
    result: dict[str, object] = dict(ports=list(ports.values()), budget=None, draw=None)
    # Older releases omit the reserved-power column. Consumption always
    # precedes guard band in the supported three/four wattage layouts.
    try:
        controllers = run('show poe controller | no-more')
    except subprocess.CalledProcessError:
        return result
    for line in controllers.splitlines():
        if not re.match(r'^\s*0\**\s+', line):
            continue
        values = re.findall(r'\b([0-9]{1,5}(?:\.[0-9]+)?)\s*[Ww]\b', line)
        if len(values) in (3, 4) and 'FAIL' not in line.upper():
            result['budget'], result['draw'] = float(values[0]), float(values[-2])
        break
    return result


REGISTRY = {'pve': _pve, 'opn': _opn,
            'ex24': lambda run: _junos(run, 24), 'ex48': lambda run: _junos(run, 48)}


def collect(kind, run):
    if kind not in REGISTRY:
        raise ValueError('unsupported kind')
    snapshot = REGISTRY[kind](run)
    return dict(kind=kind, at=datetime.now(timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ'),
                **snapshot)


_SSH = ['ssh', '-T', '-o', 'BatchMode=yes', '-o', 'StrictHostKeyChecking=yes',
        '-o', 'ConnectTimeout=6', '-o', 'ClearAllForwardings=yes', '-o', 'ForwardAgent=no',
        '-o', 'ForwardX11=no', '-o', 'PasswordAuthentication=no', '-o', 'IdentityAgent=none',
        '-o', 'KbdInteractiveAuthentication=no', '-o', 'PreferredAuthentications=publickey',
        '-o', 'ControlPath=none', '-o', 'PermitLocalCommand=no', '-o', 'ProxyCommand=none',
        '-o', 'UpdateHostKeys=no', '--']


def _destination(name):
    if not name or len(name) > 253:
        return False
    if re.fullmatch(r'[0-9.]+', name):
        try:
            return str(ipaddress.IPv4Address(name)) == name
        except ValueError:
            return False
    return all(re.fullmatch(r'[a-zA-Z0-9](?:[a-zA-Z0-9_-]{0,61}[a-zA-Z0-9])?', part)
               for part in name.split('.'))


def main(args):
    if len(args) != 2 or args[0] not in REGISTRY or not _destination(args[1]):
        print('usage: collect.py {pve|opn|ex24|ex48} DEST', file=sys.stderr)
        return 2
    kind, dest = args

    def run(command):
        return subprocess.run(_SSH + [dest, command], stdin=subprocess.DEVNULL,
                              stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                              encoding='utf-8', check=True, timeout=15).stdout

    try:
        print(json.dumps(collect(kind, run), allow_nan=False, separators=(',', ':')))
    except (OSError, subprocess.SubprocessError):
        print('SSH collection unavailable', file=sys.stderr)
        return 1
    except (ValueError, RecursionError):
        print('invalid or missing device data', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
