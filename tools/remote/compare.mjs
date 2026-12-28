import { closeSync, openSync, readFileSync, readSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { createRenderer } from '../../luci-app-e5-remote/htdocs/luci-static/resources/e5-remote/renderer.mjs';

const dir = process.argv[2];
const renderer = await createRenderer(readFileSync(new URL('../../out/remote/build/renderer.wasm', import.meta.url)));
const packets = readFileSync(join(dir, 'tasks.bin'));
const fd = openSync(join(dir, 'native.bgra'), 'r');
let frame = 0, max = 0, different = 0, offset = 0, pixels = 0, reference;
while (offset < packets.length) {
    const n = packets.readUInt32LE(offset);
    offset += 4;
    renderer.apply(packets.subarray(offset, offset + n));
    const { data } = renderer.present();
    reference ??= Buffer.alloc(data.length);
    if (readSync(fd, reference) !== data.length) throw Error('Missing reference frame');
    offset += n;
    frame++;
    let delta = 0, count = 0;
    for (let i = 0; i < data.length; i += 4) {
        const error = Math.max(Math.abs(reference[i] - data[i + 2]), Math.abs(reference[i + 1] - data[i + 1]),
                               Math.abs(reference[i + 2] - data[i]));
        if (error) count++;
        delta = Math.max(delta, error);
    }
    pixels += data.length / 4;
    different += count;
    if (process.env.VERBOSE) console.log(frame, n, count, delta);
    if (delta > max) writeFileSync(join(dir, 'worst.rgba'), data);
    max = Math.max(max, delta);
}
if (!frame || offset !== packets.length || readSync(fd, reference)) throw Error('Trace length mismatch');
closeSync(fd);
console.log({ frame, bytes: packets.length, pixels, different, max });
if (different) process.exitCode = 1;
