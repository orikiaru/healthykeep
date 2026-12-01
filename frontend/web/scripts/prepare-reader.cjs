const fs = require('node:fs');
const path = require('node:path');
const dest = path.resolve(__dirname, '../static/reader');
fs.mkdirSync(dest, {recursive:true});
function copy(from, name) {
  fs.cpSync(path.resolve(__dirname,'../node_modules',from),path.join(dest,name),{recursive:true});
}
copy('pdfjs-dist/build/pdf.min.mjs','pdf.mjs');
copy('pdfjs-dist/build/pdf.worker.min.mjs','pdf.worker.mjs');
copy('pdfjs-dist/cmaps','cmaps');
copy('pdfjs-dist/standard_fonts','fonts');
copy('tesseract.js/dist/tesseract.min.js','tesseract.min.js');
copy('tesseract.js/dist/worker.min.js','worker.min.js');
for (const suffix of ['-lstm','-simd-lstm']) {
  const file='tesseract-core'+suffix+'.wasm.js';
  copy('tesseract.js-core/'+file,file);
}
for (const lang of ['chi_sim','eng']) {
  const file=lang+'.traineddata.gz';
  copy('@tesseract.js-data/'+lang+'/4.0.0_best_int/'+file,file);
}
