// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 lo3612
// Generate Windows icon frames from the editable SVG; requires Node.js and sharp.
// Run from any directory: node tools/generate-app-icon.cjs [--file-icon]
// PNG-compressed ICO frames target modern Windows versions supported by Qt 6.

const fs = require('node:fs/promises');
const path = require('node:path');
const sharp = require('sharp');

async function main() {
    const root = path.resolve(__dirname, '..');
    if (process.argv.slice(2).some(arg => arg !== '--file-icon'))
        throw new Error('Usage: node tools/generate-app-icon.cjs [--file-icon]');
    const fileIcon = process.argv.includes('--file-icon');
    const sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256];
    const source = path.join(root, fileIcon ? 'src/icons/fileicon.svg' : 'src/remote/qbitra.svg');
    const target = fileIcon ? 'src/icons/qbittorrent_file.ico' : 'src/remote/qbitra.ico';
    const frames = await Promise.all(sizes.map(size => sharp(source)
        .resize(size, size).png().toBuffer()));
    const header = Buffer.alloc(6 + 16 * sizes.length);
    header.writeUInt16LE(1, 2);
    header.writeUInt16LE(sizes.length, 4);
    let offset = header.length;
    for (let i = 0; i < sizes.length; ++i) {
        const entry = 6 + i * 16;
        header[entry] = sizes[i] % 256;
        header[entry + 1] = sizes[i] % 256;
        header.writeUInt16LE(1, entry + 4);
        header.writeUInt16LE(32, entry + 6);
        header.writeUInt32LE(frames[i].length, entry + 8);
        header.writeUInt32LE(offset, entry + 12);
        offset += frames[i].length;
    }
    await fs.writeFile(path.join(root, target), Buffer.concat([header, ...frames]));
    console.log(`Generated ${target} with ${sizes.length} sizes from ${source}.`);
}

main().catch(error => {
    console.error(error);
    process.exitCode = 1;
});
