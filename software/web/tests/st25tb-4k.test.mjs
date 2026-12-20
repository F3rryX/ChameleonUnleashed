import test from 'node:test';
import assert from 'node:assert/strict';
import { importSt25tb4k } from '../src/documents/hf-image.mjs';
import { decodeSlotImage, encodeSlotImage } from '../src/documents/slot-image.mjs';

const flipper = (type = 'X4K', uid = 'D0 02 00 60 33 81 19 FE') =>
  [
    'Filetype: Flipper NFC device',
    'Device type: ST25TB',
    `UID: ${uid}`,
    `ST25TB Type: ${type}`,
    ...Array.from(
      { length: 128 },
      (_, block) => `Block ${block}: ${block.toString(16).padStart(2, '0')} 00 00 FF`
    ),
    'System OTP Block: FF FF FF FE'
  ].join('\n');

test('4-Kbit Flipper files become slot documents needing a Chip ID', () => {
  const document = importSt25tb4k(flipper(), 'card');
  assert.equal(document.type, 2001);
  assert.equal(document.kind, 'st25tb');
  assert.equal(document.memory.length, 128);
  assert.deepEqual(document.memory[127], [127, 0, 0, 255]);
  assert.equal(document.card.chip_id, null);
  assert.throws(() => encodeSlotImage(document), /ST25TB save/);
});

test('files for other tags are left to the shared codec', () => {
  assert.equal(importSt25tb4k(flipper('512AT'), 'card'), null);
  assert.equal(importSt25tb4k('Device type: ISO15693-3', 'card'), null);
  assert.throws(() => importSt25tb4k(flipper('X4K', 'D0 02 33 60 33 81 19 FE'), 'card'), /identity/);
  assert.throws(() => importSt25tb4k(flipper().replace('Block 100: 64', 'Block 100:'), 'card'), /Invalid/);
});

test('slot image uses the firmware wire layout with a 525-byte payload', () => {
  const document = importSt25tb4k(flipper(), 'card');
  document.card.chip_id = 0x5a;
  const wire = encodeSlotImage(document);
  assert.equal(wire.length, 530);
  assert.deepEqual([...wire.slice(0, 5)], [2, 0x07, 0xd1, 0x02, 0x0d]);
  assert.deepEqual([...wire.slice(5, 13)], [0xfe, 0x19, 0x81, 0x33, 0x60, 0, 2, 0xd0]);
  assert.deepEqual([...wire.slice(13, 17)], [0, 0, 0, 255]);
  assert.deepEqual([...wire.slice(525, 530)], [255, 255, 255, 254, 0x5a]);

  const decoded = decodeSlotImage(wire, 'card');
  assert.equal(decoded.type, 2001);
  assert.equal(decoded.card.chip_id, 0x5a);
  assert.deepEqual(decoded.card.uid, document.card.uid);
  assert.deepEqual(decoded.memory, document.memory);
  assert.deepEqual(decoded.card.system, [255, 255, 255, 254]);

  assert.throws(() => decodeSlotImage(wire.slice(1), 'card'));
  assert.throws(() => decodeSlotImage(wire.slice(0, 529), 'card'), /Invalid ST25TB/);
  const wrong = Uint8Array.from(wire);
  wrong[10] = 0x33;
  assert.throws(() => decodeSlotImage(wrong, 'card'), /Invalid ST25TB/);
});

test('4-Kbit reader windows merge into one complete capture', async () => {
  const { decodeSnapshot, mergeSnapshot } = await import('../src/device/hf-reader.mjs');
  const uid = [0xd0, 2, 0, 1, 2, 3, 4, 5];
  const card = { protocol: 'st25tb', uid, blocks: 128, block_size: 4 };
  const window = (first, last, result, system) => {
    const data = new Uint8Array(24 + 128 * 6);
    data.set([1, 2, result, 0, ...uid, 0, 128, 4, system ? 8 : 0]);
    data[19] = 0x5a;
    if (system) {
      data.fill(0xfe, 20, 24);
    }
    for (let block = first; block < last; block++) {
      data[24 + block * 6] = 1;
      data.fill(block, 26 + block * 6, 30 + block * 6);
    }
    return decodeSnapshot(data, card);
  };

  const first = window(0, 90, 2, false);
  assert.equal(first.deadline, true);
  assert.equal(first.memory[90], null);
  const merged = mergeSnapshot(first, window(90, 128, 1, true));
  assert.equal(merged.complete, true);
  assert.equal(merged.deadline, false);
  assert.deepEqual(merged.memory[127], [127, 127, 127, 127]);
  assert.deepEqual(merged.system, [254, 254, 254, 254]);
  assert.equal(mergeSnapshot(first, window(0, 90, 2, false)).complete, false);
});
