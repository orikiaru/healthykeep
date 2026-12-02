let library;
function ocrLibrary(readerRoot) {
  if (!library) library = new Promise((resolve,reject) => {
    const script=document.createElement('script');
    script.src=new URL('tesseract.min.js', readerRoot).href;
    script.onload=()=>resolve(window.Tesseract);
    script.onerror=()=>{library=null;reject(Error('本机 OCR 资源未安装'));};
    document.head.append(script);
  });
  return library;
}
function tableText(items) {
  const lines=[];
  for (const word of items.filter(w=>w.str?.trim()).map(w=>({
    text:w.str, x:w.transform[4], y:w.transform[5], h:Math.max(1,w.height)
  })).sort((a,b)=>b.y-a.y || a.x-b.x)) {
    let line=lines.at(-1);
    if(!line || Math.abs(line.y-word.y)>Math.max(2,word.h*0.38)){
      line={y:word.y,words:[]};lines.push(line);
    }
    line.words.push(word);
  }
  return lines.map(line=>line.words.sort((a,b)=>a.x-b.x).map(w=>w.text).join('  ')).join('\n');
}
export async function readFile(file,signal,progress,readerPath='./reader/') {
  const readerRoot=new URL(readerPath, document.baseURI);
  let worker, task;
  const cancel=()=>{if(worker)worker.terminate();if(task)task.destroy();};
  signal.addEventListener('abort',cancel,{once:true});
  const ocr=async img=>{
    signal.throwIfAborted();
    if(!worker){
      const lib=await ocrLibrary(readerRoot);
      worker=await lib.createWorker('chi_sim+eng',1,{workerPath:new URL('worker.min.js',readerRoot).href,
        corePath:readerRoot.href,langPath:readerRoot.href,
        workerBlobURL:false});
      signal.throwIfAborted();
      await worker.setParameters({preserve_interword_spaces:'1'});
    }
    return (await worker.recognize(img)).data.text.trim();
  };
  try{
    const bytes=new Uint8Array(await file.arrayBuffer());
    if(new TextDecoder().decode(bytes.subarray(0,5))!=='%PDF-'){
      progress('正在本机识别照片…');
      const image=await createImageBitmap(file);
      try{
        if(image.width*image.height>32000000)throw Error('照片像素过大，请缩小后上传');
        const scale=Math.min(1,2200/Math.max(image.width,image.height));
        const canvas=document.createElement('canvas');
        canvas.width=Math.max(1,Math.round(image.width*scale));canvas.height=Math.max(1,Math.round(image.height*scale));
        canvas.getContext('2d').drawImage(image,0,0,canvas.width,canvas.height);
        const content=await ocr(canvas);if(!content)throw Error('未识别到文字，请上传清晰的结果页');return content;
      }finally{image.close();}
    }
    const pdfjs=await import(/* @vite-ignore */ new URL('pdf.mjs', readerRoot).href);
    pdfjs.GlobalWorkerOptions.workerSrc=new URL('pdf.worker.mjs', readerRoot).href;
    task=pdfjs.getDocument({data:bytes,isEvalSupported:false,cMapUrl:new URL('cmaps/',readerRoot).href,
      cMapPacked:true,standardFontDataUrl:new URL('fonts/',readerRoot).href});
    const pdf=await task.promise;
    if(pdf.numPages>80)throw Error('请选择不超过 80 页的检查结果页');
    const pages=[];
    for(let i=1;i<=pdf.numPages;i++){
      signal.throwIfAborted();progress('正在读取第 '+i+' / '+pdf.numPages+' 页…');
      const page=await pdf.getPage(i);
      let content=tableText((await page.getTextContent()).items);
      // A scan may still have a short selectable header or page number.
      if(content.replace(/\s/g,'').length<20){
        const size=page.getViewport({scale:1});
        const viewport=page.getViewport({scale:Math.min(2.2,2200/Math.max(size.width,size.height))});
        const canvas=document.createElement('canvas');canvas.width=Math.ceil(viewport.width);canvas.height=Math.ceil(viewport.height);
        await page.render({viewport,canvasContext:canvas.getContext('2d')}).promise;
        content=(await ocr(canvas)) || content;
      }
      if (content.trim()) pages.push("【PDF 第 " + i + " 页】\n" + content);
      page.cleanup();
    }
    const content=pages.join('\n\n').trim();
    if(!content)throw Error('未读到文字，请重新选择文件');
    return content;
  }finally{
    signal.removeEventListener('abort',cancel);
    if(worker&&!signal.aborted)await worker.terminate();
    if(task&&!signal.aborted)await task.destroy();
  }
}
