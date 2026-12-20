export const ST25TB = {
  INFO: 2305,
  READ: 2306,
  DUMP: 2307,
  WRITE: 2311,
  TYPE: 2000,
  TYPE_4K: 2001,
  BLOCKS_4K: 128,
  UID_BYTES: 8,
  BLOCK_BYTES: 4,
  BLOCKS: 16,
  SYSTEM_BLOCK: 255,
  COUNTER_BLOCKS: [5, 6],
  IDENTITY_BYTES: 11,
  TEAROFF_PATH: '/api/st25tb/tearoff',
  BYTES: 20,
  DONE: 3,
  SUCCESS: 0,
  TRANSPORT_ERROR: 5,
  CURRENT_VALID: 1,
  CLEANUP_COMPLETE: 2,
  POLL_MS: 1000
};

export function st25tbName(uid) {
  // UID header: family, ST manufacturer, product.
  if (uid?.[0] !== 0xd0 || uid[1] !== 0x02) {
    return 'ST25TB/SRx';
  }
  if (uid[2] === 0x33) {
    return 'ST25TB512-AT';
  }
  if (uid[2] === 0x1b) {
    return 'SRI512 / ST25TB512-AC';
  }
  if (uid[2] >= 0x18 && uid[2] <= 0x1b) {
    return 'SRI512';
  }
  // 4-Kbit products: SRIX4K 0x00..0x03 and 0x0c..0x0f, ST25TB04K 0x1c..0x1f.
  const family = uid[2] >> 2;
  if (family === 0 || family === 3) {
    return 'SRIX4K';
  }
  return family === 7 ? 'ST25TB04K' : 'ST25TB/SRx';
}

// Identity bytes are MSB-first: family, manufacturer, product.
export function st25tbIdentityValid(type, [family, manufacturer, product]) {
  if (family !== 0xd0 || manufacturer !== 2) {
    return false;
  }
  return type === ST25TB.TYPE_4K
    ? [0, 3, 7].includes(product >> 2)
    : type === ST25TB.TYPE && product === 0x33;
}

export const isSt25tb4k = (type) => type === ST25TB.TYPE_4K;
export const st25tbBlocks = (type) => (isSt25tb4k(type) ? ST25TB.BLOCKS_4K : ST25TB.BLOCKS);

export function st25tbIdentity(data) {
  const [chip_id, blocks, block_size] = data.slice(ST25TB.UID_BYTES);
  if (
    data.length !== ST25TB.IDENTITY_BYTES ||
    ![0, ST25TB.BLOCKS, ST25TB.BLOCKS_4K].includes(blocks) ||
    block_size !== ST25TB.BLOCK_BYTES
  ) {
    return null;
  }

  return {
    protocol: 'st25tb',
    uid: Array.from(data.slice(0, ST25TB.UID_BYTES)),
    chip_id,
    blocks,
    block_size
  };
}

export function encodeSt25tbTearoff(uid, block, target) {
  return new Uint8Array([
    ...uid,
    block,
    target & 255,
    (target >>> 8) & 255,
    (target >>> 16) & 255,
    target >>> 24
  ]);
}

const CURRENT = 4;
const TARGET = 8;
const ATTEMPTS = 12;
const DELAY_US = 16;
const SECONDS = 18;

export function decodeSt25tbTearoff(data) {
  const [state, outcome, block, flags] = data;
  if (data.length !== ST25TB.BYTES || state > ST25TB.DONE || outcome > ST25TB.TRANSPORT_ERROR) {
    throw new Error('Invalid tearoff state');
  }

  const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
  // Four header bytes, three LE32 fields, two LE16 fields.
  return {
    state,
    outcome,
    block,
    flags,
    current: view.getUint32(CURRENT, true),
    target: view.getUint32(TARGET, true),
    attempts: view.getUint32(ATTEMPTS, true),
    delay_us: view.getUint16(DELAY_US, true),
    seconds: view.getUint16(SECONDS, true)
  };
}
