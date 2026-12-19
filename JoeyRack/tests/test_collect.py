import io
import json
import subprocess
import unittest
from contextlib import redirect_stdout, redirect_stderr
from unittest.mock import patch

from tools import collect as c


class Collector(unittest.TestCase):
    def test_cluster(self):
        data = {
            'pvesh get /cluster/status --output-format json': json.dumps([
                dict(type='cluster', name='demo', quorate=1),
                dict(type='node', name='a', online=1)]),
            'pvesh get /cluster/resources --output-format json': json.dumps([
                dict(type='node', node='a', cpu=.125, maxcpu=8, mem=42, maxmem=84, uptime=3),
                dict(type='qemu', node='a', vmid=100, name='vm', status='running'),
                dict(type='lxc', node='a', vmid=101, template=1),
                dict(type='storage', node='a', storage='disk', disk=0, maxdisk=90, status='available')])}
        result = c.collect('pve', data.__getitem__)
        self.assertRegex(result.pop('at'), r'^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ$')
        self.assertEqual(result, dict(kind='pve', cluster='demo', quorate=True,
            nodes=[dict(name='a', online=True, cpu=12.5, cores=8, mem=42, maxmem=84, uptime=3)],
            guests=[dict(id=100, name='vm', type='qemu', node='a', state='running')],
            pools=[dict(name='disk', node='a', used=0, total=90, state='available')]))

    def test_standalone_partial_metrics(self):
        rows = [dict(type='node', node='a', status='online', cpu=2, mem=-1, uptime=0),
                dict(type='storage', storage='missing', node='a', status='unknown'),
                dict(type='lxc', node='a', vmid='102', template='0', status='stopped')]
        replies = iter(['[{"type":"node","name":"a","online":1}]', json.dumps(rows)])
        data = c.collect('pve', lambda _: next(replies))
        self.assertEqual((data['cluster'], data['quorate']), ('', None))
        self.assertEqual(data['nodes'], [dict(name='a', online=True, cpu=None, uptime=0)])
        self.assertEqual(data['pools'], [])
        self.assertEqual(data['guests'][0]['id'], 102)

    def test_invalid_pve(self):
        for raw in ('[]', '{}', '[null]', 'not json', '[{"type":"node","name":42}]'):
            with self.subTest(raw=raw), self.assertRaises(ValueError):
                c.collect('pve', lambda _: raw)

    def test_offline_and_status_fallback(self):
        replies = iter(['[{"type":"cluster","name":"test","quorate":"0"}]',
                        '[{"type":"node","node":"b","status":"offline","cpu":0}]'])
        data = c.collect('pve', lambda _: next(replies))
        self.assertIs(data['quorate'], False)
        self.assertEqual(data['nodes'], [dict(name='b', online=False, cpu=None)])

    def test_router_physical_only(self):
        replies = {'/usr/local/sbin/opnsense-version -v': 'OPNsense 25.1.1_2-amd64\nFreeBSD',
                   '/sbin/ifconfig -a': """igc0: flags=1<UP>
    ether 00:00:00:00:00:00
    inet 192.0.2.1
    media: Ethernet autoselect (2500Base-T <full-duplex>)
    status: active
ix1: flags=1<UP>
    media: Ethernet autoselect
    status: no carrier
em2: flags=1<UP>
    media: Ethernet autoselect
vlan01: flags=1<UP>
    media: Ethernet 1000baseT
    status: active
bridge0: flags=1<UP>
    status: active
lo0: flags=1<UP>
"""}
        result = c.collect('opn', replies.__getitem__)
        self.assertEqual(result['version'], '25.1.1_2-amd64')
        self.assertEqual(result['ports'], [dict(name='igc0', link='up', speed='2500Base-T'),
            dict(name='ix1', link='down', speed=''), dict(name='em2', link='unknown', speed='')])

    def test_junos_independent_columns(self):
        data = {'show interfaces terse | no-more': """Interface Admin Link
ge-0/0/0 up down
ge-0/0/0.0 up up eth-switch
ge-1/0/2 up up
ge-0/0/1 up up
ge-0/0/24 up up
ge-0/0/48 up up
""", 'show poe interface | no-more': """ge-0/0/0 Enabled ON 15.4W Low 3.2W 2
ge-0/0/1 Enabled OFF 30W High 0.0W 0
ge-0/0/2 Disabled OFF 30W Low - -
ge-0/0/3 Enabled FAULT 15.4W Low - -
ge-1/0/4 Enabled ON 30W Low 4W 1
"""}
        data['show poe controller | no-more'] = 'No status available'
        for kind, count in [('ex24', 24), ('ex48', 48)]:
            result = c.collect(kind, data.__getitem__)
            self.assertIsNone(result['budget'])
            ports = result['ports']
            self.assertEqual(len(ports), count)
            self.assertEqual(ports[0], dict(name='ge-0/0/0', link='down', poe='on', watts=3.2))
            self.assertEqual(ports[1], dict(name='ge-0/0/1', link='up', poe='off', watts=0))
            self.assertEqual(ports[2], dict(name='ge-0/0/2', link='unknown', poe='disabled', watts=None))
            self.assertEqual(ports[3]['poe'], 'fault')
            self.assertIsNone(ports[3]['watts'])
            self.assertEqual(ports[4]['poe'], 'unknown')
            self.assertEqual(ports[-1]['name'], f'ge-0/0/{count-1}')
        self.assertEqual(ports[24]['link'], 'up')

    def test_controller_member_zero(self):
        responses = iter(['ge-0/0/8 up up', 'ge-0/0/8 Enabled ON 2P/AT 30W Low 4.1W 2',
                          '1 500W 1W 0W Class AT_MODE Enabled\n0** 422.50W 7.25W 0W Class AT_MODE Disabled'])
        snapshot = c.collect('ex48', lambda _: next(responses))
        self.assertEqual(snapshot['budget'], 422.5)
        self.assertEqual(snapshot['draw'], 7.25)
        self.assertEqual(snapshot['ports'][8]['watts'], 4.1)

    def test_multi_node(self):
        status = [dict(type='cluster', name='test', quorate=0),
                  dict(type='node', name='alpha', online=1), dict(type='node', name='beta', online=0)]
        rows = [dict(type='node', node='alpha', cpu=.02), dict(type='node', node='beta', cpu=.1),
                dict(type='lxc', node='alpha', vmid=100, name='sample',status='running')]
        responses = iter(map(json.dumps, (status, rows)))
        snapshot = c.collect('pve', lambda _: next(responses))
        self.assertFalse(snapshot['quorate'])
        self.assertEqual([n['online'] for n in snapshot['nodes']], [True, False])
        self.assertEqual(snapshot['guests'][0]['node'], 'alpha')

    def test_unavailable(self):
        for kind in ('other', 'opn', 'ex24', 'ex48'):
            with self.subTest(kind=kind), self.assertRaises(ValueError):
                c.collect(kind, lambda _: 'ge-1/0/0 up up')
        with self.assertRaises(ValueError):
            c.collect('opn', lambda _: '25.1')

    def cli(self, args, replies):
        out, err = io.StringIO(), io.StringIO()
        with patch('subprocess.run', side_effect=replies) as ssh, redirect_stdout(out), redirect_stderr(err):
            rc = c.main(args)
        return rc, out.getvalue(), err.getvalue(), ssh

    def test_cli_transport(self):
        for dest in ('switch_a', 'switch-1.example', '192.0.2.4'):
            replies = [subprocess.CompletedProcess([], 0, text) for text in ('ge-0/0/0 up up', '', '')]
            rc, out, err, ssh = self.cli(['ex24', dest], replies)
            self.assertEqual((rc, err), (0, ''))
            self.assertEqual(json.loads(out)['ports'][0]['poe'], 'unknown')
            self.assertEqual(ssh.call_count, 3)
            for call, cmd in zip(ssh.call_args_list, ['show interfaces terse | no-more',
                                                      'show poe interface | no-more', 'show poe controller | no-more']):
                argv = call.args[0]
                self.assertIsInstance(argv, list)
                self.assertEqual(argv[0], 'ssh')
                self.assertEqual(argv[-2:], [dest, cmd])
                for option in ('BatchMode=yes', 'StrictHostKeyChecking=yes', 'ForwardAgent=no',
                               'ClearAllForwardings=yes', 'PasswordAuthentication=no'):
                    self.assertIn(option, argv)
                self.assertIs(call.kwargs['stdin'], subprocess.DEVNULL)
                self.assertIs(call.kwargs['stderr'], subprocess.DEVNULL)
                self.assertFalse(call.kwargs.get('shell'))
                self.assertGreater(call.kwargs['timeout'], 0)

    def test_cli_invalid_input_never_starts_ssh(self):
        cases = [[], ['pve'], ['pve', 'a', 'b'], ['bad', 'a']]
        cases.extend(['pve', dest] for dest in ('', 'a b', 'a\n', 'a@b', '-a', 'ssh://a',
                     'a/b', 'a:22', 'a..b', '999.1.1.1', '1.2.3', 'a' * 254))
        for args in cases:
            with self.subTest(args=args):
                rc, out, err, ssh = self.cli(args, [])
                ssh.assert_not_called()
                self.assertNotEqual(rc, 0)
                self.assertEqual(out, '')
                self.assertTrue(0 < len(err) < 100)

    def test_cli_does_not_echo_errors(self):
        for error in [OSError('private'), subprocess.TimeoutExpired('private', 1),
                      subprocess.CalledProcessError(1, 'private'),
                      subprocess.CompletedProcess([], 0, 'private')]:
            rc, out, err, _ = self.cli(['opn', 'router'], [error])
            self.assertNotEqual(rc, 0)
            self.assertEqual(out, '')
            self.assertNotIn('private', err)
            self.assertTrue(0 < len(err) < 100)
