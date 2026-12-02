'use strict';
let csrf = '';
const $ = id => document.getElementById(id);
function message(text, error=false){const el=$('message');el.textContent=text;el.className=error?'error':'';clearTimeout(message.timer);message.timer=setTimeout(()=>el.textContent='',6000);}
async function api(path, options={}){
 const headers={'Content-Type':'application/json'};if(csrf)headers['X-CSRF-Token']=csrf;
 const response=await fetch(path,{...options,headers,credentials:'same-origin',cache:'no-store'});
 const result=await response.json();if(!response.ok||result.ok===false)throw new Error(result.error||result.message||'操作失败');return result;
}
async function refresh(){
 try{const result=await api('/api/faces');const list=$('faces');list.replaceChildren();
 if(!result.faces.length){const empty=document.createElement('p');empty.className='empty';empty.textContent='还没有录入人脸。';list.append(empty);return;}
 for(const face of result.faces){const row=document.createElement('div');row.className='face-row';const name=document.createElement('span');name.className='face-name';name.textContent=face.name;const actions=document.createElement('div');actions.className='actions';
 const rename=document.createElement('button');rename.className='secondary small';rename.textContent='改名';rename.onclick=async()=>{const value=prompt('请输入新姓名',face.name);if(value===null)return;try{await api('/api/rename',{method:'POST',body:JSON.stringify({id:face.id,name:value.trim()})});message('姓名已更新');await refresh();}catch(e){message(e.message,true);}};
 const remove=document.createElement('button');remove.className='danger small';remove.textContent='删除';remove.onclick=async()=>{if(!confirm('确定删除“'+face.name+'”的人脸记录吗？'))return;try{await api('/api/delete',{method:'POST',body:JSON.stringify({id:face.id})});message('人脸记录已删除');await refresh();}catch(e){message(e.message,true);}};
 actions.append(rename,remove);row.append(name,actions);list.append(row);}}
 catch(e){message(e.message,true);}}
$('login-form').onsubmit=async e=>{e.preventDefault();try{const result=await api('/api/login',{method:'POST',body:JSON.stringify({password:$('password').value})});csrf=result.csrf;$('password').value='';$('login-panel').hidden=true;$('dashboard').hidden=false;$('logout').hidden=false;await refresh();}catch(err){message(err.message,true);}};
$('logout').onclick=async()=>{try{await api('/api/logout',{method:'POST',body:'{}'});}catch(e){}csrf='';$('dashboard').hidden=true;$('login-panel').hidden=false;$('logout').hidden=true;};
$('refresh').onclick=refresh;
$('photo').onchange=()=>{const file=$('photo').files[0];const img=$('preview');if(img.dataset.url)URL.revokeObjectURL(img.dataset.url);if(file){img.dataset.url=URL.createObjectURL(file);img.src=img.dataset.url;img.hidden=false;}else img.hidden=true;};
$('add-form').onsubmit=async e=>{e.preventDefault();const file=$('photo').files[0];if(!file||file.size>2*1024*1024){message('请选择不超过 2 MB 的图片',true);return;}const button=$('add-button');button.disabled=true;button.textContent='正在检测…';
 try{const base64=await new Promise((resolve,reject)=>{const reader=new FileReader();reader.onload=()=>resolve(String(reader.result).split(',')[1]);reader.onerror=reject;reader.readAsDataURL(file);});const add=await api('/api/photo',{method:'POST',body:JSON.stringify({name:$('name').value.trim(),image:base64})});let result;
 for(let i=0;i<40;i++){await new Promise(r=>setTimeout(r,500));const response=await api('/api/job?id='+encodeURIComponent(add.job_id));result=response.result;if(!result.pending)break;}
 if(!result||result.pending)throw new Error('检测超时，请稍后刷新列表');if(!result.ok)throw new Error(result.message||'未能录入');message(result.message||'录入成功');$('add-form').reset();$('preview').hidden=true;await refresh();}
 catch(err){message(err.message||'添加失败',true);}finally{button.disabled=false;button.textContent='检测并添加';}};
