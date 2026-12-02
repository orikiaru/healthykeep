import { defineConfig } from 'vite'
import uni from '@dcloudio/vite-plugin-uni'

export default defineConfig({
  plugins: [uni()],
  // The prebuilt ESM bundle avoids treating zlib's C preprocessor comments as uni-app directives.
  resolve: { alias: [{ find: /^pdf-lib$/, replacement: require.resolve('pdf-lib/dist/pdf-lib.esm.min.js') }] },
  server: {
    host: '127.0.0.1',
    proxy: {
      '/api': process.env.HEALTHYKEEP_API_ORIGIN || 'http://127.0.0.1:8766',
    },
  },
})
