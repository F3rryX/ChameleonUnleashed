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
