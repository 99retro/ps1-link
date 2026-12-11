// The memory card's format as the Link's page handles it: the part of web/index.html between
// //<mc> and //</mc>, run alone.   node test/test_mc.js
const fs = require('fs'), path = require('path'), assert = require('assert');
const page = fs.readFileSync(path.join(__dirname, '..', 'web', 'index.html'), 'utf8');
const code = page.slice(page.indexOf('//<mc>'), page.indexOf('//</mc>'));
const mc = new Function(code + '\nreturn {mcSum, mcIs, mcDir, mcFree, mcHead, mcDelete, mcExport, mcImport};')();

// A formatted, empty card.
function blank() {
  const img = new Uint8Array(131072);
  img[0] = 0x4D; img[1] = 0x43; img[127] = mc.mcSum(img, 0);
  for (let i = 1; i < 16; i++) { const at = i * 128; img[at] = 0xA0; img[at + 8] = img[at + 9] = 0xFF; img[at + 127] = mc.mcSum(img, at); }
  return img;
}
// A save as a .mcs file: n blocks, a title in full-width Shift-JIS as games write it, a two-colour icon.
function save(name, n, fill) {
  const out = new Uint8Array(128 + n * 8192).fill(fill, 128);
  out[0] = 0x51; out[4] = (n * 8192) & 255; out[5] = (n * 8192) >> 8 & 255; out[6] = (n * 8192) >> 16; out[8] = out[9] = 0xFF;
  for (let k = 0; k < name.length; k++) out[10 + k] = name.charCodeAt(k);
  out[10 + name.length] = 0;
  out[127] = mc.mcSum(out, 0);                                                              // the directory frame's checksum, as in a real file
  const head = 128;
  out[head] = 0x53; out[head + 1] = 0x43; out[head + 2] = 0x11; out[head + 3] = n;
  out.fill(0, head + 4, head + 96);
  const title = [0x82, 0x73, 0x82, 0x64, 0x82, 0x72, 0x82, 0x73, 0x81, 0x40, 0x82, 0x50];   // "ＴＥＳＴ　１"
  out.set(title, head + 4);
  out.fill(0, head + 96, head + 128);
  out[head + 98] = 0x1F; out[head + 99] = 0x00;                                             // colour 1: red
  for (let i = 0; i < 128; i++) out[head + 128 + i] = (i >> 3) & 1 ? 0x11 : 0x00;            // rows of colour 1, rows of colour 0
  return out;
}

const img = blank();
assert(mc.mcIs(img) && !mc.mcIs(new Uint8Array(131072)));
assert.deepStrictEqual(mc.mcDir(img), []);
assert.strictEqual(mc.mcFree(img).length, 15);

// two saves go in, one of them two blocks long
const a = save('BASLUS-00067DRAX00', 1, 0xAA), b = save('BASLUS-00594GAME', 2, 0xBB);
assert.strictEqual(mc.mcImport(img, a), '');
assert.strictEqual(mc.mcImport(img, b), '');
let dir = mc.mcDir(img);
assert.deepStrictEqual(dir.map(s => [s.name, s.blocks]), [['BASLUS-00067DRAX00', [1]], ['BASLUS-00594GAME', [2, 3]]]);
assert.strictEqual(mc.mcFree(img).length, 12);
for (let i = 1; i < 16; i++) assert.strictEqual(img[i * 128 + 127], mc.mcSum(img, i * 128), 'directory frame ' + i + ' checksum');
assert.deepStrictEqual([img[2 * 128], img[3 * 128]], [0x51, 0x53]);                          // first and last of a two-block save
assert.deepStrictEqual([img[2 * 128 + 8], img[2 * 128 + 9], img[3 * 128 + 8], img[3 * 128 + 9]], [2, 0, 0xFF, 0xFF]);   // 2 -> block 3 -> end

// what the list shows
const head = mc.mcHead(img.subarray(8192, 8192 + 256));
assert.strictEqual(head.title, 'TEST 1');
assert.deepStrictEqual(Array.from(head.icon.subarray(0, 4)), [0, 0, 0, 255]);               // colour 0: black
assert.deepStrictEqual(Array.from(head.icon.subarray(16 * 4, 16 * 4 + 4)), [255, 0, 0, 255]);   // second row: colour 1, red

// a save comes out as it went in
assert.deepStrictEqual(Buffer.from(mc.mcExport(img, dir[0])), Buffer.from(a));
const out = mc.mcExport(img, dir[1]);
assert.deepStrictEqual(Buffer.from(out.subarray(128)), Buffer.from(b.subarray(128)));
assert.deepStrictEqual(Buffer.from(out.subarray(10, 31)), Buffer.from(b.subarray(10, 31)));

// what does not go in
assert.strictEqual(mc.mcImport(img, a), 'exists');
assert.strictEqual(mc.mcImport(img, new Uint8Array(500)), 'format');
assert.strictEqual(mc.mcImport(img, new Uint8Array(128 + 8192)), 'format');
assert.strictEqual(mc.mcImport(img, save('BIG', 13, 1)), 'full');
const before = Buffer.from(img);
assert.strictEqual(mc.mcImport(img, save('BIG', 13, 1)), 'full');
assert(before.equals(Buffer.from(img)), 'a refused save leaves the card as it was');

// deleting frees the blocks and leaves the other save alone
mc.mcDelete(img, dir[1]);
dir = mc.mcDir(img);
assert.deepStrictEqual(dir.map(s => s.name), ['BASLUS-00067DRAX00']);
assert.strictEqual(mc.mcFree(img).length, 14);
assert.strictEqual(mc.mcImport(img, save('BIG', 13, 1)), '');
assert.strictEqual(mc.mcDir(img).find(s => s.name === 'BIG').blocks.length, 13);
assert.strictEqual(mc.mcFree(img).length, 1);
console.log('memory card format tests passed');
