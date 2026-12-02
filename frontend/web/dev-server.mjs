// Serve the production build and proxy the API on loopback for local use.
import http from 'node:http';
import {createReadStream} from 'node:fs';
import {stat} from 'node:fs/promises';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
const root=path.join(path.dirname(fileURLToPath(import.meta.url)),'dist');
const port=Number(process.env.HEALTHYKEEP_WEB_PORT||8765), upstream=Number(process.env.HEALTHYKEEP_API_PORT||8766);
const mime={'.html':'text/html; charset=utf-8','.js':'text/javascript','.mjs':'text/javascript','.css':'text/css','.wasm':'application/wasm','.gz':'application/gzip'};
http.createServer(async(req,res)=>{
  if(req.url.startsWith('/api/')){
    const proxy=http.request({hostname:'127.0.0.1',port:upstream,path:req.url,method:req.method,headers:req.headers},response=>{res.writeHead(response.statusCode,response.headers);response.pipe(res);});
    proxy.on('error',()=>{if(!res.headersSent)res.writeHead(502,{'Content-Type':'text/plain; charset=utf-8'});res.end('业务服务未连接');});
    res.on('close',()=>{if(!res.writableEnded)proxy.destroy();});req.pipe(proxy);return;
  }
  try{
    if(!['GET','HEAD'].includes(req.method))throw Error();
    const name=decodeURIComponent(new URL(req.url,'http://localhost').pathname);
    const staticPath = (name === '/mobile' || name === '/mobile/') ? '/mobile/index.html' : name;
    const file=path.resolve(root,'.'+(staticPath==='/'?'/index.html':staticPath));
    if(!file.startsWith(root+path.sep))throw Error();
    const info=await stat(file);if(!info.isFile())throw Error();
    res.writeHead(200,{'Content-Type':mime[path.extname(file)]||'application/octet-stream','Content-Length':info.size,'Cache-Control':name.startsWith('/reader/')?'private, max-age=3600':'no-store'});
    if(req.method==='HEAD')res.end();else createReadStream(file).on('error',()=>res.destroy()).pipe(res);
  }catch{res.writeHead(404);res.end();}
}).listen(port,'127.0.0.1',()=>console.log('HealthyKeep Web listening on '+port));
