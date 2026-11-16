'use strict';
let imageTarget=null, imageTargets=[], imageRows=[], imageOffset=0, imageGeneration=0, activeImage=null;
let imageDirty=false, imageSaveTimer, imageSaveChain=Promise.resolve(), imageZoom=1;
let projectDraft=null, projectDirty=false, projectSaveTimer, projectSaveChain=Promise.resolve(), observedProject;
let imageMarkers=[], imageIdeas=[];
const imageURL=(item,variant)=>`sketch-image://image/${encodeURIComponent(item.id)}/${variant}?revision=${item.revision}`;
const sameImageTarget=(a,b)=>a&&b&&a.type===b.type&&a.id===b.id&&(a.recordingId||'')===(b.recordingId||'');
const imageMessage=(text,error=false)=>{ $('imageStatus').textContent=text; $('imageStatus').classList.toggle('error',error); };
function updateImageTargets(){
    imageTargets=[];
    for(const p of projects)imageTargets.push({type:'project',id:p.id,recordingId:'',label:`Project: ${p.name||'Untitled'}`});
    for(const r of rows)if(!r.missing)imageTargets.push({type:'recording',id:r.id,recordingId:r.id,label:`Recording: ${r.title||r.track||r.id}`});
    if(current){
        if(!imageTargets.some(t=>t.type==='recording'&&t.id===current.id))imageTargets.push({type:'recording',id:current.id,recordingId:current.id,label:`Recording: ${current.title}`});
        for(const m of imageMarkers)imageTargets.push({type:'marker',id:m.id,recordingId:current.id,label:`Marker: ${m.name||m.id} · ${duration(m.frame/current.sampleRate)}`});
        for(const i of imageIdeas)imageTargets.push({type:'idea',id:i.id,recordingId:current.id,label:`Idea: ${i.title||i.id}`});
    }
    $('imageContext').replaceChildren();let all=document.createElement('option');all.value='';all.textContent='All library images';$('imageContext').append(all);
    imageTargets.forEach((t,i)=>{let o=document.createElement('option');o.value=String(i);o.textContent=t.label;$('imageContext').append(o);});
    let index=imageTargets.findIndex(t=>sameImageTarget(t,imageTarget));$('imageContext').value=index<0?'':String(index);
    for(const id of ['captureImage','pasteImage','addImage'])$(id).disabled=!imageTarget;
}
async function setImageTarget(target){
    await flushImageEdits();imageTarget=target;imageOffset=0;updateImageTargets();await refreshImages();
}
window.imagePasteContext=()=>imageTarget?{target:imageTarget,stripMetadata:$('stripImageMetadata').checked}:null;
window.imageImportFinished=async(result,error)=>{
    if(error){imageMessage(error,true);return;}
    if(result.cancelled)return;
    let imported=result.images||[],errors=result.errors||[];
    await refreshImages();imageMessage(`Added ${imported.length} image${imported.length===1?'':'s'}.${errors.length?' '+errors.join('\n'):''}`,!!errors.length);
    if(imported.length===1){await openImageViewer(imported[0].id);$('imageCaption').focus();}
};
async function importImages(operation){
    let args=imagePasteContext();if(!args)throw Error('Select a project or recording before adding images.');
    imageMessage(operation==='captureScreenshot'?'Choose a source for one screenshot…':'Importing image…');
    try{await imageImportFinished(await api(operation,args),'');}catch(e){imageMessage(String(e),true);}
}
async function refreshImages(){
    let generation=++imageGeneration;let args={query:$('imageSearch').value.trim(),offset:imageOffset};if(imageTarget)args.target=imageTarget;
    let result=await api('listImages',args);if(generation!==imageGeneration)return;imageRows=result.images;
    $('imageHeading').textContent=imageTarget?`${imageTarget.type[0].toUpperCase()+imageTarget.type.slice(1)} images`:'All library images';
    $('imageGallery').replaceChildren(...imageRows.map(item=>{
        let card=document.createElement('article');card.className='imageCard';let b=button('',()=>openImageViewer(item.id));
        let image=document.createElement('img');image.alt=item.title||'Image attachment';image.loading='lazy';if(!item.missing)image.src=imageURL(item,'thumbnail');
        image.onerror=()=>{image.removeAttribute('src');image.alt='Image unavailable — open for details';};b.append(image);card.append(b);
        let title=document.createElement('strong');title.textContent=item.title||'Untitled image';card.append(title);
        let caption=document.createElement('p');caption.textContent=item.caption||'';card.append(caption);
        let detail=document.createElement('small');detail.textContent=`${item.missing?'Missing original · ':''}${new Date(item.createdUTC).toLocaleDateString()} · ${item.links.length} association${item.links.length===1?'':'s'}`;card.append(detail);return card;
    }));
    $('imagePreviousPage').disabled=imageOffset===0;$('imageNextPage').disabled=imageRows.length<200;
    imageMessage(imageRows.length?`${imageRows.length} images`:'No images here yet. Paste, drop, or add an image.');
    let stats=await api('imageStorageStatistics');$('imageStorage').textContent=`Library images: ${stats.count} · Originals ${bytes(stats.originalBytes)} · Previews ${bytes(stats.cacheBytes)} · ${stats.missing} missing`;
}
function paintImageZoom(){let image=$('fullImage');let ratio=window.devicePixelRatio||1;image.style.width=`${image.naturalWidth*imageZoom/ratio}px`;image.style.height=`${image.naturalHeight*imageZoom/ratio}px`;$('imageZoom').textContent=`${Math.round(imageZoom*100)}%`;}
function fitImage(){let image=$('fullImage'),viewport=$('imageViewport');if(!image.naturalWidth)return;imageZoom=Math.min(viewport.clientWidth/image.naturalWidth,viewport.clientHeight/image.naturalHeight)*(window.devicePixelRatio||1);paintImageZoom();}
async function openImageViewer(id){
    await flushImageEdits();let result=await api('getImage',{id});activeImage=result.image;imageDirty=false;
    for(const field of ['title','caption','notes'])$('image'+field[0].toUpperCase()+field.slice(1)).value=activeImage[field]||'';
    $('imageTags').value=activeImage.tags.join(', ');$('imageSaveState').textContent='Saved';$('viewerHeading').textContent=activeImage.title||'Image attachment';
    for(const field of ['imageTitle','imageCaption','imageNotes','imageTags','linkImage','trashImage','repairImage'])$(field).disabled=!!activeImage.metadataMissing;
    $('imageProperties').textContent=`${activeImage.width} × ${activeImage.height} · ${activeImage.mime} · ${bytes(activeImage.bytes)} · ${activeImage.source}${activeImage.metadataMissing?' · Attachment folder or metadata is missing. Restore the complete owning folder and refresh.':activeImage.missing?' · Original is missing. Restore its owning folder and refresh.':''}`;
    $('fullImage').onload=fitImage;$('fullImage').onerror=()=>{$('imageProperties').textContent+=' · Preview unavailable; check original integrity or restore the image.';};
    $('fullImage').src=imageURL(activeImage,'display');renderImageAssociations();if(!$('imageViewer').open)$('imageViewer').showModal();
}
function renderImageAssociations(){
    $('imageAssociations').replaceChildren(...activeImage.links.map(link=>{
        let row=document.createElement('p');row.textContent=`${link.type}: ${link.label||link.id}${link.available===false?' (unavailable)':''}${link.tapeFrame!==undefined?` · frame ${link.tapeFrame} (${link.timingProvenance}, ${link.timingState||'unknown'})`:''}`;
        if(!activeImage.metadataMissing)row.append(button('Remove association',async()=>{await flushImageEdits();let r=await api('unlinkImage',{id:activeImage.id,revision:activeImage.revision,target:link});activeImage=r.image;renderImageAssociations();await refreshImages();}));return row;
    }));
}
async function flushImageEdits(){
    clearTimeout(imageSaveTimer);if(!imageDirty)return imageSaveChain;let item=activeImage;
    const patch={title:$('imageTitle').value,caption:$('imageCaption').value,notes:$('imageNotes').value,tags:[...new Set($('imageTags').value.split(',').map(t=>t.trim()).filter(Boolean))]};imageDirty=false;
    $('imageSaveState').textContent='Saving…';imageSaveChain=imageSaveChain.catch(()=>{}).then(async()=>{try{let r=await api('updateImageMetadata',{id:item.id,revision:item.revision,patch});Object.assign(item,r.image);$('imageSaveState').textContent='Saved';$('viewerHeading').textContent=item.title;}catch(e){imageDirty=true;$('imageSaveState').textContent='Not saved — '+e;throw e;}});return imageSaveChain;
}
async function flushProjectNotes(){
    clearTimeout(projectSaveTimer);if(!projectDirty)return projectSaveChain;let draft=projectDraft,description=$('projectDescription').value;projectDirty=false;$('projectSaveState').textContent='Saving…';
    projectSaveChain=projectSaveChain.catch(()=>{}).then(async()=>{try{let r=await api('saveProject',{id:draft.id,name:draft.name,revision:draft.revision||0,description});Object.assign(draft,r.project);let p=projects.find(p=>p.id===draft.id);if(p)Object.assign(p,r.project);$('projectSaveState').textContent='Saved';}catch(e){projectDirty=true;$('projectSaveState').textContent='Not saved — '+e;throw e;}});return projectSaveChain;
}
const audioFlush=flush;
flush=async()=>{await audioFlush();await flushProjectNotes();await flushImageEdits();};window.flushAnnotations=flush;
const audioList=list;
list=async()=>{
    await audioList();updateImageTargets();
    if(observedProject!==projectId){await flushProjectNotes();observedProject=projectId;projectDraft=projects.find(p=>p.id===projectId)||null;$('projectNotes').hidden=!projectDraft;
        $('projectDescription').value=projectDraft?.description||'';$('projectSaveState').textContent=projectDraft?'Saved':'';
        await setImageTarget(projectDraft?{type:'project',id:projectDraft.id,recordingId:''}:null);
    }
};
const audioShow=show;
show=async(id, visualId)=>{
  if(window.openSharedEditor){await window.openSharedEditor(id, visualId||'');return;}
  await audioShow(id, visualId);
  let detail=await api('getMarkers',{id});imageMarkers=detail.markers;imageIdeas=detail.ideas;updateImageTargets();
  await setImageTarget({type:'recording',id,recordingId:id});
  for(const [element,items,type] of [[$('markers'),imageMarkers,'marker'],[$('ideas'),imageIdeas,'idea']]){
    let existing=[...element.children];
    items.forEach((item,i)=>{let original=existing[i];if(!original)return;original.insertAdjacentElement('afterend',button('Images',()=>setImageTarget({type,id:item.id,recordingId:id})));});
  }
};
window.refreshImagesView=refreshImages;
// Keep marker navigation and image selection separate: neither changes marker/Idea coordinates.
$('projectDescription').oninput=()=>{projectDirty=true;$('projectSaveState').textContent='Pending…';clearTimeout(projectSaveTimer);projectSaveTimer=setTimeout(()=>flushProjectNotes().catch(e=>imageMessage(String(e),true)),500);};
for(const field of ['imageTitle','imageCaption','imageNotes','imageTags'])$(field).oninput=()=>{imageDirty=true;$('imageSaveState').textContent='Pending…';clearTimeout(imageSaveTimer);imageSaveTimer=setTimeout(()=>flushImageEdits().catch(e=>imageMessage(String(e),true)),500);};
$('projectImages').onclick=run(async()=>{await setImageTarget({type:'project',id:projectId,recordingId:''});$('recordingsSection').hidden=true;$('imageSection').hidden=false;});
$('allImages').onclick=run(async()=>{await flush();await setImageTarget(null);$('recordingsSection').hidden=true;$('imageSection').hidden=false;$('toolsSection').hidden=true;});
$('imageContext').onchange=run(()=>setImageTarget($('imageContext').value===''?null:imageTargets[Number($('imageContext').value)]));
$('pasteImage').onclick=run(()=>importImages('pasteImage'));$('addImage').onclick=run(()=>importImages('addImages'));$('captureImage').onclick=run(()=>importImages('captureScreenshot'));$('capturePrivacy').onclick=run(()=>api('screenPrivacySettings'));
$('imageRefresh').onclick=run(refreshImages);$('imageSearch').oninput=()=>{clearTimeout($('imageSearch').timer);$('imageSearch').timer=setTimeout(run(async()=>{imageOffset=0;await refreshImages();}),250);};
$('imagePreviousPage').onclick=run(async()=>{imageOffset=Math.max(0,imageOffset-200);await refreshImages();});$('imageNextPage').onclick=run(async()=>{imageOffset+=200;await refreshImages();});
$('closeImageViewer').onclick=run(async()=>{await flushImageEdits();$('imageViewer').close();await refreshImages();});$('imageViewer').addEventListener('cancel',event=>{event.preventDefault();$('closeImageViewer').click();});
$('fitImage').onclick=fitImage;$('actualImage').onclick=()=>{imageZoom=1;paintImageZoom();};$('zoomInImage').onclick=()=>{imageZoom=Math.min(16,imageZoom*1.25);paintImageZoom();};$('zoomOutImage').onclick=()=>{imageZoom=Math.max(.025,imageZoom/1.25);paintImageZoom();};
for(const [id,op] of [['openOriginalImage','openImage'],['revealOriginalImage','revealImageInFinder'],['copyOriginalImage','copyImage']])$(id).onclick=run(()=>api(op,{id:activeImage.id}));
for(const [id,direction] of [['previousImage',-1],['nextImage',1]])$(id).onclick=run(async()=>{let index=imageRows.findIndex(i=>i.id===activeImage.id),next=imageRows[index+direction];if(next)await openImageViewer(next.id);});
$('linkImage').onclick=run(async()=>{await flushImageEdits();updateImageTargets();let selected=await dialog('Link the same image to another context',[['target','Context','',imageTargets.map((t,i)=>[String(i),t.label])]]);if(!selected)return;let target=imageTargets[Number(selected.target)];if(!target)throw Error('Select a project or recording first.');let r=await api('linkImage',{id:activeImage.id,revision:activeImage.revision,target});activeImage=r.image;renderImageAssociations();await refreshImages();});
$('trashImage').onclick=run(async()=>{await flushImageEdits();if(!await dialog('Move this image and all its associations to macOS Trash?',[]))return;await api('deleteImage',{id:activeImage.id,revision:activeImage.revision,confirmed:true});activeImage=null;$('imageViewer').close();await refreshImages();});
let pan=null;$('imageViewport').onpointerdown=e=>{if(e.button!==0)return;pan={x:e.clientX,y:e.clientY,left:$('imageViewport').scrollLeft,top:$('imageViewport').scrollTop};$('imageViewport').setPointerCapture(e.pointerId);e.preventDefault();};$('imageViewport').onpointermove=e=>{if(pan){$('imageViewport').scrollLeft=pan.left+pan.x-e.clientX;$('imageViewport').scrollTop=pan.top+pan.y-e.clientY;}};$('imageViewport').onpointerup=()=>pan=null;
// File-drop bytes/URLs are handled natively by AttachmentWebView, never accepted as JS filesystem paths.
$('imageDrop').ondragover=e=>{e.preventDefault();$('imageDrop').classList.add('dragging');};$('imageDrop').ondragleave=()=>$('imageDrop').classList.remove('dragging');$('imageDrop').ondrop=e=>{e.preventDefault();$('imageDrop').classList.remove('dragging');};
document.addEventListener('paste',event=>{if([...event.clipboardData?.items||[]].some(i=>i.type.startsWith('image/'))&&imageTarget){event.preventDefault();run(()=>importImages('pasteImage'))();}});
window.applyImageLaunchContext=async ctx=>{if(ctx.attachmentContext?.id)await setImageTarget(ctx.attachmentContext);};
$('repairImage').onclick=run(async()=>{await flushImageEdits();let result=await api('repairImage',{id:activeImage.id,revision:activeImage.revision});if(!result.cancelled){await openImageViewer(activeImage.id);await refreshImages();}});

let imageLibraryRoot;
window.resetImageLibrary=root=>{if(imageLibraryRoot===root)return;imageLibraryRoot=root;++imageGeneration;observedProject=undefined;imageTarget=null;imageRows=[];imageMarkers=[];imageIdeas=[];activeImage=null;projectDraft=null;$('imageGallery').replaceChildren();$('imageViewer').close();};
