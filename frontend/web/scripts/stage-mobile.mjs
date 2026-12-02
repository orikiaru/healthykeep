import { access, cp, rm } from 'node:fs/promises';

const build = new URL('../../client/dist/build/h5/', import.meta.url);
const destination = new URL('../static/mobile/', import.meta.url);

await access(new URL('index.html', build));
await rm(destination, { recursive: true, force: true });
await cp(build, destination, { recursive: true });
await cp(new URL('index.html', build), new URL('../static/index.html', import.meta.url));
