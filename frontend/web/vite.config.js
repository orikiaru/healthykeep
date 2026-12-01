import { defineConfig } from 'vite';
import vue from '@vitejs/plugin-vue';
export default defineConfig({plugins:[vue()], publicDir: 'static', base:'./', server:{host:'127.0.0.1',port:8765,strictPort:true,proxy:{'/api':'http://127.0.0.1:8766'}}});
