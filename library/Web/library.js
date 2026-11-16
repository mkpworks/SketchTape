'use strict';
const $ = id => document.getElementById(id);
const api = (operation, args = {}) => window.webkit.messageHandlers.library.postMessage({version:1,operation,arguments:args});
let context={}, rows=[], projects=[], collections=[], collectionRevision=0, collection=null, current=null, projectId='', favorites=false, offset=0;
let selected=new Set(), saveTimer, dirty=false, saveChain=Promise.resolve(), listGeneration=0, detailGeneration=0, playingId='';
const bytes=n=>{let u=['B','KiB','MiB','GiB','TiB'],i=0;while(n>=1024&&i<4){n/=1024;i++;}return `${n.toFixed(i?1:0)} ${u[i]}`;};
const duration=n=>`${Math.floor(n/60)}:${String(Math.floor(n%60)).padStart(2,'0')}`;
function notice(text,error=false){$('notice').textContent=text;$('notice').classList.toggle('error',error);}
function run(fn){return async()=>{try{await fn();}catch(e){notice(String(e),true);}};}
function button(text, action){let b=document.createElement('button');b.textContent=text;b.onclick=run(action);return b;}
async function dialog(title, fields){$('dialogTitle').textContent=title;$('dialogFields').replaceChildren();let inputs={};for(const [key,label,value,options] of fields){let l=document.createElement('label');l.textContent=label;let input=document.createElement(options?'select':'input');if(options) for(const [v,t] of options){let o=document.createElement('option');o.value=v;o.textContent=t;input.append(o);}input.value=value??'';l.append(input);inputs[key]=input;$('dialogFields').append(l);}let d=$('editDialog');d.showModal();return new Promise(resolve=>{d.onclose=()=>resolve(d.returnValue==='ok'?Object.fromEntries(Object.entries(inputs).map(([k,i])=>[k,i.value])):null);});}
async function registries(){projects=(await api('listProjects')).projects;let c=await api('listCollections');collections=c.collections;collectionRevision=c.revision;
$('projects').replaceChildren(...projects.map(p=>button(p.name||'Untitled Project',async()=>{await flush();projectId=p.id;collection=null;favorites=false;offset=0;await list();})));
$('collections').replaceChildren(...collections.map(c=>button(c.title,async()=>{await flush();collection=c;projectId='';favorites=false;offset=0;await list();})));
}
async function list(){let gen=++listGeneration;let result=await api('listRecordings',{query:$('search').value,projectId,favorites,sort:$('sort').value,limit:200,offset});if(gen!==listGeneration)return;rows=result.recordings;
if(collection){ // Resolve ordered members by ID, including recordings beyond the current query page.
 const resolved=await Promise.all(collection.items.map(async id=>{try{return (await api('getRecording',{id})).recording;}catch{return {id,title:'Missing recording',missing:true,duration:0,bytes:0};}}));if(gen!==listGeneration)return;rows=resolved;
}
$('scope').textContent=collection?collection.title:favorites?'Favorites':projectId?(projects.find(p=>p.id===projectId)?.name||'Current project'):'All recordings';
$('rows').replaceChildren();for(const r of rows){let tr=document.createElement('tr');tr.classList.toggle('active',r.id===current?.id);let cell=document.createElement('td'),check=document.createElement('input');check.type='checkbox';check.checked=selected.has(r.id);check.setAttribute('aria-label',`Select ${r.title}`);check.onchange=()=>check.checked?selected.add(r.id):selected.delete(r.id);cell.append(check);tr.append(cell);cell=document.createElement('td');cell.append(button(`${r.favorite?'★ ':''}${r.title||'Untitled recording'}`,()=>show(r.id)));let date=document.createElement('small');date.textContent=r.missing?'Unavailable':new Date(r.createdUTC).toLocaleString();cell.append(date);tr.append(cell);for(const text of [`${r.projectName||'Unassigned'} / ${r.track||'Track'}`,duration(r.duration),bytes(r.bytes)]){let td=document.createElement('td');td.textContent=text;tr.append(td);}$('rows').append(tr);}
$('previous').disabled=offset===0||!!collection;$('next').disabled=rows.length<200||!!collection;$('page').textContent=`${rows.length} recordings${collection?'':` · Page ${1+offset/200}`}`;
$('collectionDetails').hidden=!collection;if(collection)renderMembers();
let stats=await api('getStorageStatistics',{projectId});$('storage').textContent=`${stats.recordings} recordings · ${bytes(stats.bytes)} indexed storage · ${bytes(stats.availableBytes)} available on library volume`;
}
function renderMembers(){$('members').replaceChildren(...collection.items.map((id,i)=>{let li=document.createElement('li');li.textContent=rows.find(r=>r.id===id)?.title||id;li.append(button('↑',async()=>{if(i>0){let items=[...collection.items];[items[i-1],items[i]]=[items[i],items[i-1]];await saveCollection({...collection,items});}}),button('↓',async()=>{if(i<collection.items.length-1){let items=[...collection.items];[items[i+1],items[i]]=[items[i],items[i+1]];await saveCollection({...collection,items});}}),button('Remove',()=>saveCollection({...collection,items:collection.items.filter(v=>v!==id)})));return li;}));}
async function saveCollection(c){let out=await api('saveCollection',{...c,revision:collectionRevision});collectionRevision=out.revision;collection=out.collections.find(x=>x.id===c.id)||out.collections.at(-1);await registries();await list();}
function patch(){return {title:$('title').value,notes:$('notes').value,tags:[...new Set($('tags').value.split(',').map(v=>v.trim()).filter(Boolean))],favorite:$('favorite').checked,status:$('status').value};}
async function flush(){clearTimeout(saveTimer);if(!dirty)return saveChain;const rec=current, change=patch();dirty=false;$('saveState').textContent='Saving…';saveChain=saveChain.catch(()=>{}).then(async()=>{try{let result=await api('updateRecordingMetadata',{id:rec.id,revision:rec.revision,patch:change});Object.assign(rec,result.recording);$('saveState').textContent='Saved';}catch(e){dirty=true;$('saveState').textContent='Not saved — '+e;throw e;}});return saveChain;}
async function show(id, visualId){
  await flush();
  if(window.openSharedEditor){await window.openSharedEditor(id, visualId||'');return;}
  let gen=++detailGeneration;let result=await api('getRecording',{id});if(gen!==detailGeneration)return;current=result.recording;$('detail').hidden=false;$('noSelection').hidden=true;for(const k of ['title','notes','status'])$(k).value=current[k];$('tags').value=current.tags.join(', ');$('favorite').checked=current.favorite;$('saveState').textContent='Saved';$('technical').textContent=`${current.format} · ${current.sampleRate} Hz · ${current.channels} channels · ${current.frames} committed frames · ${bytes(current.bytes)}${current.finalized?'':' · Recording not finalized'}`;
let waveform=await api('getWaveform',{id});if(gen!==detailGeneration)return;let canvas=$('waveform'),ctx=canvas.getContext('2d');ctx.clearRect(0,0,512,90);ctx.strokeStyle='#98dbc4';ctx.beginPath();waveform.peaks.forEach(([low,high],i)=>{ctx.moveTo(i,45-Math.min(1,high)*42);ctx.lineTo(i,45-Math.max(-1,low)*42);});ctx.stroke();
if(current.musicalContext){let m=current.musicalContext;$('technical').textContent+=` · ${m.initialTempo} BPM · ${m.numerator}/${m.denominator} (${m.source}${m.changed?', changes during recording':''})`;}
let m=await api('getMarkers',{id});if(gen!==detailGeneration)return;const jump=async frame=>{if(playingId!==id){await api('play',{id});playingId=id;}await api('playback',{action:'seek',seconds:frame/current.sampleRate});};$('markers').replaceChildren(...m.markers.map(m=>button(`${duration(m.frame/current.sampleRate)} · ${m.name||'Marker'}`,()=>jump(m.frame))));$('ideas').replaceChildren(...m.ideas.map(i=>button(i.title||'Idea',()=>jump(i.first))));}
for(const k of ['title','notes','tags','favorite','status'])$(k).addEventListener('input',()=>{dirty=true;$('saveState').textContent='Pending…';clearTimeout(saveTimer);saveTimer=setTimeout(()=>flush().catch(e=>notice(String(e),true)),500);});
$('sort').onchange=run(list);
$('refresh').onclick=run(async()=>{await flush();notice('Indexing recordings…');let r=await api('refresh');await registries();await list();notice(`Indexed ${r.count} recordings.${r.errors.length?' '+r.errors.map(e=>`${e.folder}: ${e.error}`).join('\n'):''}`,r.errors.length>0);});
$('choose').onclick=run(async()=>{await flush();await api('chooseLibrary');projectId='';collection=null;current=null;selected.clear();$('detail').hidden=true;await reloadContext();});
$('all').onclick=run(async()=>{await flush();projectId='';favorites=false;collection=null;offset=0;await list();});$('favorites').onclick=run(async()=>{await flush();projectId='';favorites=true;collection=null;offset=0;await list();});
$('previous').onclick=run(async()=>{offset=Math.max(0,offset-200);await list();});$('next').onclick=run(async()=>{offset+=200;await list();});
$('selectAll').onclick=()=>{rows.forEach(r=>selected.add(r.id));list().catch(e=>notice(String(e),true));};$('clearSelection').onclick=()=>{selected.clear();list().catch(e=>notice(String(e),true));};
$('play').onclick=run(async()=>{if(playingId===current.id)await api('playback',{action:'resume'});else await api('play',{id:current.id});playingId=current.id;});$('pause').onclick=run(()=>api('playback',{action:'pause'}));$('stop').onclick=run(async()=>{await api('playback',{action:'stop'});playingId='';});$('seek').onchange=run(()=>api('playback',{action:'seek',seconds:Number($('seek').value)}));
$('reveal').onclick=run(()=>api('revealInFinder',{id:current.id}));$('export').onclick=run(async()=>{notice('Preparing WAV copy…');await api('exportWave',{id:current.id});notice('WAV copy exported; source recording preserved.');});
$('newProject').onclick=run(async()=>{let value=await dialog('New logical project',[['name','Project name','']]);if(value){await api('saveProject',value);await registries();}});
$('newCollection').onclick=run(async()=>{let value=await dialog('New collection',[['title','Title',''],['artist','Artist',''],['description','Description','']]);if(value)await saveCollection({...value,items:[...selected]});});
$('renameCollection').onclick=run(async()=>{let value=await dialog('Edit collection',[['title','Title',collection.title],['artist','Artist',collection.artist],['description','Description',collection.description]]);if(value)await saveCollection({...collection,...value});});
$('deleteCollection').onclick=run(async()=>{let value=await dialog('Delete collection? Recordings will remain.',[]);if(value){await api('deleteCollection',{id:collection.id,revision:collectionRevision});collection=null;await registries();await list();}});
$('applyBulk').onclick=run(async()=>{await flush();let ids=[...selected];if(!ids.length)throw Error('Select recordings first.');let action=$('bulkAction').value,change={};
if(action==='archive'){let confirmation=await dialog('Archive losslessly? The original CAF is removed only after bit-exact verification. Older Sketch Tape versions cannot read archived tapes.',[]);if(!confirmation)return;}
if(action==='collection'){let value=await dialog('Add to collection',[['id','Collection','',collections.map(c=>[c.id,c.title])]]);if(!value)return;let c=collections.find(c=>c.id===value.id);if(!c)throw Error('Create a collection first.');await saveCollection({...c,items:[...new Set([...c.items,...ids])]});return;}
if(['archive','export','aac'].includes(action)){let jobOperation={archive:'archiveLossless',export:'exportWave',aac:'exportAAC'}[action];let job=await api('createJob',{jobOperation,ids});notice(`Job queued: ${job.jobId}`);await jobs();return;}
if(action==='favorite'||action==='unfavorite')change.favorite=action==='favorite';
else if(action==='tag'){let value=await dialog('Add tag',[['tag','Tag','']]);if(!value||!value.tag.trim())return;change.tag=value.tag.trim();}
else if(action==='project'){let value=await dialog('Assign project',[['id','Project','',projects.map(p=>[p.id,p.name])]]);if(!value)return;let p=projects.find(p=>p.id===value.id);if(!p)throw Error('Create a project first.');change.projectId=p.id;change.projectName=p.name;}
else if(action!=='export'&&action!=='archive'&&action!=='aac')throw Error('Choose a bulk action.');
let errors=[],done=0;for(const id of ids){notice(`Processing ${++done} of ${ids.length}…`);try{if(action==='aac')await api('exportAAC',{id,bitrate:256000});else if(action==='archive')await api('archiveLossless',{id,removeOriginal:true});else if(action==='export')await api('exportWave',{id});else{let r=(await api('getRecording',{id})).recording;let p={...change};if(p.tag){p.tags=[...new Set([...r.tags,p.tag])];delete p.tag;}await api('updateRecordingMetadata',{id,revision:r.revision,patch:p});}}catch(e){errors.push(`${id}: ${e}`);}}
await registries();await list();if(current)await show(current.id);notice(`Completed ${ids.length-errors.length} of ${ids.length}.${errors.length?'\n'+errors.join('\n'):''}`,!!errors.length);
});
setInterval(async()=>{try{let p=await api('playback');$('seek').max=p.duration||1;$('seek').value=p.position;$('position').textContent=`${duration(p.position)} / ${duration(p.duration)}`;}catch{}},500);
window.reloadContext=async()=>{try{await flush();context=await api('context');if(window.resetImageLibrary)window.resetImageLibrary(context.root);projectId=context.projectId;collection=null;offset=0;$('root').textContent=context.root;notice('Indexing recordings…');let r=await api('refresh');await registries();await list();if(context.recordingId)await show(context.recordingId);if(window.applyImageLaunchContext)await window.applyImageLaunchContext(context);notice(`Indexed ${r.count} recordings.${r.errors.length?' '+r.errors.map(e=>`${e.folder}: ${e.error}`).join('\n'):''}`,!!r.errors.length);}catch(e){notice(String(e),true);}};
reloadContext();

window.flushAnnotations=flush;
window.__shellFlush=flush;

function showRecordingsView(){
  $('recordingsSection').hidden=false;
  $('imageSection').hidden=true;
  $('toolsSection').hidden=true;
}
function showImagesView(){
  $('recordingsSection').hidden=true;
  $('imageSection').hidden=false;
  $('toolsSection').hidden=true;
}
function showToolsView(){
  $('recordingsSection').hidden=true;
  $('imageSection').hidden=true;
  $('toolsSection').hidden=false;
}
$('viewRecordings')?.addEventListener('click',run(async()=>{await flush();showRecordingsView();await list();}));
$('viewImages')?.addEventListener('click',run(async()=>{await flush();showImagesView();if(window.refreshImagesView)await window.refreshImagesView();}));
$('libraryTools')?.addEventListener('click',run(async()=>{await flush();showToolsView();await jobs();}));
$('enterSelect')?.addEventListener('click',()=>{$('bulkToolbar').hidden=false;$('enterSelect').hidden=true;});
$('exitSelect')?.addEventListener('click',()=>{$('bulkToolbar').hidden=true;$('enterSelect').hidden=false;selected.clear();list().catch(()=>{});});
$('openEditor')?.addEventListener('click',run(async()=>{if(current)await show(current.id);}));
$('search').oninput=()=>{clearTimeout($('search').timer);$('search').timer=setTimeout(run(async()=>{
  offset=0;
  const query=$('search').value.trim();
  if(!query){$('searchHits').hidden=true;await list();return;}
  try{
    const result=await api('searchLibrary',{query,projectId,favorites,limit:50,offset:0});
    const hits=result.hits||[];
    $('searchHits').hidden=false;
    $('searchHits').replaceChildren(...hits.map(hit=>{
      const row=document.createElement('p');
      const label=hit.kind==='visual'?`Visual · ${hit.visualLabel||hit.excerpt||hit.visualId}`:`Recording · ${hit.title||hit.recordingId}`;
      row.append(button(label,()=>show(hit.recordingId, hit.visualId||'')));
      if(hit.excerpt){const ex=document.createElement('small');ex.textContent=hit.excerpt;row.append(ex);}
      return row;
    }));
    if(!hits.length) $('searchHits').textContent='No matches';
  }catch(e){await list();}
}),250);};

$("rebuild").onclick=run(async()=>{await flush();notice("Rebuilding catalog from portable metadata…");const result=await api("rebuild");await registries();await list();notice(`Rebuilt ${result.count} recordings. ${result.errors.map(e=>e.error).join("; ")}`,!!result.errors.length);});

let jobBusy=false;
async function jobs(){if(jobBusy)return;jobBusy=true;try{let result=await api('getJobs');$('jobs').replaceChildren(...result.jobs.slice().reverse().map(j=>{let p=document.createElement('p');p.textContent=`${j.operation||'Job'} · ${j.status} · ${Math.round((j.progress||0)*100)}%${j.error?' · '+j.error:''}`;if(['queued','running'].includes(j.status))p.append(button('Cancel',()=>api('cancelJob',{id:j.id})));if(j.status==='queued')p.append(button('Resume',()=>api('executeJob',{id:j.id})));for(let item of j.items||[])if(item.error){let e=document.createElement('small');e.textContent=` ${item.id}: ${item.error}`;p.append(e);}return p;}));}finally{jobBusy=false;}}
setInterval(()=>jobs().catch(()=>{}),2000);

$('music').onclick=run(async()=>{
    await flush();
    let mode=await dialog('Export collection to Music',[['mode','Destination','playlist',[['playlist','New playlist / update previous export'],['album','Personal album / update previous export'],['existing','Existing playlist']]]]);if(!mode)return;
    let playlistId='';if(mode.mode==='existing'){let result=await api('listMusicPlaylists');let selected=await dialog('Choose Music playlist',[['id','Playlist','',result.playlists.map(p=>[p.id,p.name])]]);if(!selected)return;playlistId=selected.id;}
    notice('Preparing AAC copies and importing into Music…');let result=await api('exportCollectionToMusic',{id:collection.id,album:mode.mode==='album',playlistId});notice(result.message+(result.errors.length?'\n'+result.errors.map(e=>e.error).join('\n'):' Playlist order verified.'),!!result.errors.length);
});

$('waveform').addEventListener('click',event=>{if(!current)return;let bounds=$('waveform').getBoundingClientRect();let seconds=(event.clientX-bounds.left)/bounds.width*current.duration;run(async()=>{if(playingId!==current.id){await api('play',{id:current.id});playingId=current.id;}await api('playback',{action:'seek',seconds});})();});
