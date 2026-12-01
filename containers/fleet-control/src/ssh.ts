// How this service connects to a device, in one place because five call sites must agree.
//
// HOST KEYS ARE NOT CHECKED, and that is a decision rather than a shortcut. These are
// physical devices on a private network that get reflashed routinely, and a reflashed card
// presents a CHANGED key, which no amount of accept-new accepts -- so checking only ever
// refuses a card that has just been written. The threat it would guard against is someone
// impersonating a campod to feed us camera frames and accelerometer samples, which is not
// on this fleet's radar.
//
// GlobalKnownHostsFile too: left at the default, a system-wide entry could still refuse a
// connection with nothing to clear.

import { findNode, hostOf, type FleetNode, type Inventory } from './inventory.js';

export const SSH_NO_HOST_KEY_ARGS = [
  '-o', 'StrictHostKeyChecking=no',
  '-o', 'UserKnownHostsFile=/dev/null',
  '-o', 'GlobalKnownHostsFile=/dev/null',
];

/** The same, as the single string ANSIBLE_SSH_ARGS wants. */
export const SSH_NO_HOST_KEY_ARGS_STR = SSH_NO_HOST_KEY_ARGS.join(' ');

/** What reaching a device needs from the caller. ActionContext carries all three. */
export interface SshContext {
  inventory: Inventory;
  privateKeyPath: string;
  sshTimeoutSec: number;
}

/** The node a `via` names, for the reachability check and the hop itself. */
export function hopOf(node: FleetNode, inv: Inventory): FleetNode | undefined {
  if (node.via === undefined) return undefined;
  const hop = findNode(inv, node.via);
  if (hop === undefined) throw new Error(`${node.name}: via ${node.via}, which is not in the roster`);
  return hop;
}

/**
 * The ProxyCommand for a node reached through another, or undefined.
 *
 * `-W` rather than `-J`: `-i` does not carry to a jump host, so `-J` presents no key to the
 * hop and is refused (docs/coordinator-network.md, "Reaching a campod through the
 * coordinator"). The hop only forwards TCP; the device authenticates the key itself.
 */
export function proxyCommand(node: FleetNode, ctx: SshContext): string | undefined {
  const hop = hopOf(node, ctx.inventory);
  if (hop === undefined) return undefined;
  return [
    'ssh', '-i', ctx.privateKeyPath, '-o', 'BatchMode=yes', ...SSH_NO_HOST_KEY_ARGS,
    '-o', `ConnectTimeout=${ctx.sshTimeoutSec}`, '-W', '%h:%p', `${ctx.inventory.user}@${hostOf(hop)}`,
  ].join(' ');
}

/** Every argument to `ssh` up to the remote command, for one node. */
export function sshTo(node: FleetNode, ctx: SshContext): string[] {
  const proxy = proxyCommand(node, ctx);
  return [
    '-i', ctx.privateKeyPath,
    '-o', 'BatchMode=yes',
    ...SSH_NO_HOST_KEY_ARGS,
    '-o', `ConnectTimeout=${ctx.sshTimeoutSec}`,
    ...(proxy === undefined ? [] : ['-o', `ProxyCommand=${proxy}`]),
    `${ctx.inventory.user}@${hostOf(node)}`,
  ];
}
