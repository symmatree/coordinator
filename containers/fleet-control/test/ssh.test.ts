import { describe, it } from 'node:test';
import assert from 'node:assert/strict';
import { parseInventory, findNode } from '../src/inventory.js';
import { proxyCommand, sshTo } from '../src/ssh.js';
import { openRadio, type ActionContext } from '../src/actions.js';

const inventory = parseInventory({
  nodes: [
    { name: 'coordinator', role: 'coordinator', host: 'coordinator.local.symmatree.com' },
    { name: 'campod-se', role: 'campod', host: 'campod-se.local.symmatree.com' },
    { name: 'campod-sw', role: 'campod', host: '10.55.0.13', via: 'coordinator' },
  ],
});
const ctx: ActionContext = {
  inventory,
  privateKeyPath: '/secrets/ssh/id',
  sshTimeoutSec: 7,
  bus: { url: '', settleMs: 10 },
  workflows: { namespace: 'fleet-control', template: 'fleet-control-playbook' },
  github: { repo: 'o/r', workflow: 'ansible-payload.yaml', ref: 'main' },
};

describe('sshTo', () => {
  it('connects straight to a node with no via', () => {
    const args = sshTo(findNode(inventory, 'campod-se')!, ctx);
    assert.equal(args.at(-1), 'pi@campod-se.local.symmatree.com');
    assert.ok(!args.some((a) => a.startsWith('ProxyCommand=')));
  });

  it('reaches a via node at its own address, forwarded by the hop', () => {
    const args = sshTo(findNode(inventory, 'campod-sw')!, ctx);
    assert.equal(args.at(-1), 'pi@10.55.0.13');
    const proxy = args.find((a) => a.startsWith('ProxyCommand='));
    assert.ok(proxy, 'a ProxyCommand option');
  });
});

describe('proxyCommand', () => {
  it('is undefined for a node with no via', () => {
    assert.equal(proxyCommand(findNode(inventory, 'campod-se')!, ctx), undefined);
  });

  it('presents the key to the hop and forwards with -W, not -J', () => {
    // -J does not carry -i to the hop, which then refuses (docs/coordinator-network.md).
    const cmd = proxyCommand(findNode(inventory, 'campod-sw')!, ctx)!;
    assert.match(cmd, /^ssh -i \/secrets\/ssh\/id /);
    assert.match(cmd, / -W %h:%p pi@coordinator\.local\.symmatree\.com$/);
    assert.doesNotMatch(cmd, / -J /);
  });
});

describe('inventory via', () => {
  it('refuses a via that names no node', () => {
    assert.throws(() =>
      parseInventory({ nodes: [{ name: 'campod-sw', role: 'campod', via: 'coordinator' }] }),
    /not in the roster/);
  });

  it('refuses a via through a node that is itself reached via another', () => {
    assert.throws(() =>
      parseInventory({
        nodes: [
          { name: 'coordinator', role: 'coordinator' },
          { name: 'campod-se', role: 'campod', via: 'coordinator' },
          { name: 'campod-sw', role: 'campod', via: 'campod-se' },
        ],
      }),
    /itself reached via/);
  });
});

describe('openRadio', () => {
  it('does nothing for a node reached directly', async () => {
    await openRadio(findNode(inventory, 'campod-se')!, ctx);
  });

  it('refuses a via node when there is no bus to open its radio with', async () => {
    await assert.rejects(() => openRadio(findNode(inventory, 'campod-sw')!, ctx), /no pod bus/);
  });
});
