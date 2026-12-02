import { defineConfig } from 'vite';
import vue from '@vitejs/plugin-vue';
import { fileURLToPath } from 'node:url';

function serveMobileIndex(server) {
  server.middlewares.use((request, response, next) => {
    request.url = request.url.replace(/^\/(?:mobile\/?|index\.html)?(?=\?|$)/, '/mobile/index.html');
    next();
  });
}

export default defineConfig({
  plugins: [vue(), {name: 'mobile-entry', configureServer: serveMobileIndex, configurePreviewServer: serveMobileIndex}],
  publicDir: 'static',
  build: { rollupOptions: { input: fileURLToPath(new URL('./desktop.html', import.meta.url)) } },
  base: './',
  server: {host: '127.0.0.1', port: 8765, strictPort: true, proxy: {'/api': 'http://127.0.0.1:8766'}}
});
