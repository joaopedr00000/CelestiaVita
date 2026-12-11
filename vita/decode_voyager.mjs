// SPDX-License-Identifier: GPL-2.0-or-later
import { NodeIO } from '@gltf-transform/core';
import { ALL_EXTENSIONS } from '@gltf-transform/extensions';
import draco3d from 'draco3dgltf';
const [source, output] = process.argv.slice(2);
if (!source || !output) throw new Error('Expected source and destination GLB');
const io = new NodeIO()
    .registerExtensions(ALL_EXTENSIONS)
    .registerDependencies({'draco3d.decoder': await draco3d.createDecoderModule()});
const document = await io.read(source);
const root = document.getRoot();
const compression = root.listExtensionsUsed().find(e => e.extensionName === 'KHR_draco_mesh_compression');
if (!compression) throw new Error('Expected NASA Draco-compressed source');
let triangles = 0;
for (const mesh of root.listMeshes()) {
    for (const prim of mesh.listPrimitives()) {
        const pos = prim.getAttribute('POSITION');
        if (!pos || !pos.getArray() || !pos.getArray().every(Number.isFinite)) throw new Error('Invalid decoded POSITION');
        if (prim.getMode() !== 4) throw new Error('Unexpected primitive mode');
        const indices = prim.getIndices();
        triangles += (indices ? indices.getCount() : pos.getCount()) / 3;
    }
}
if (!Number.isInteger(triangles) || triangles <= 100) throw new Error('Insufficient decoded geometry');
compression.dispose();
await io.write(output, document);
console.log('VOYAGER native Draco decode verified:', triangles, 'triangles');
