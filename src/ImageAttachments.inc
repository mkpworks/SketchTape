// Included in Library.mm: shares the existing catalog, path validation and durable IO helpers.
// All work is performed on Library workers, never the audio callback.
namespace imageAttachments {
constexpr uint64_t maxBytes=100ull<<20, maxPixels=40'000'000;
NSString *idString(id value) {
    require([value isKindOfClass:NSString.class] && [[NSUUID alloc] initWithUUIDString:value],"Invalid image/project UUID");
    return value;
}
Path inside(const Path &root,const Path &path) {
    auto absolute=fs::weakly_canonical(path), base=fs::canonical(root);
    auto relative=absolute.lexically_relative(base);
    if(relative.empty() || *relative.begin()==".." || relative.is_absolute()) throw std::runtime_error("Image path is outside the library: "+path.string()+" (root "+root.string()+")");
    Path walk=base;
    auto lexical=path.lexically_normal().lexically_relative(root.lexically_normal());
    if(lexical.empty() || *lexical.begin()=="..") lexical=relative;
    for(const auto &part:lexical) {
        require(part!="..","Unsafe image path");walk/=part;require(!fs::is_symlink(walk),"Image storage may not use symbolic links");
    }
    return root/relative;
}
NSString *hash(NSData *data) {
    require(data!=nil,"Cannot read image bytes");
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];CC_SHA256(data.bytes,CC_LONG(data.length),digest);
    NSMutableString *value=[NSMutableString string];for(auto byte:digest)[value appendFormat:@"%02x",byte];return value;
}
struct Source {
    CGImageSourceRef source=nullptr;
    size_t width=0,height=0;
    NSString *extension=nil,*mime=nil;
    explicit Source(NSData *data) {
        require(data && data.length>0 && data.length<=maxBytes,"Image must be nonempty and no larger than 100 MiB");
        source=CGImageSourceCreateWithData((__bridge CFDataRef)data,(__bridge CFDictionaryRef)@{(id)kCGImageSourceShouldCache:@NO});
        try {
            require(source && CGImageSourceGetCount(source)>0,"The file is not a readable image");
            NSString *type=(__bridge NSString *)CGImageSourceGetType(source);
            NSDictionary *formats=@{@"public.png":@[@"png",@"image/png"],@"public.jpeg":@[@"jpg",@"image/jpeg"],@"public.tiff":@[@"tiff",@"image/tiff"],@"public.heic":@[@"heic",@"image/heic"],@"public.heif":@[@"heif",@"image/heif"]};
            NSArray *format=formats[type];require(format!=nil,"Supported images are PNG, JPEG, TIFF, HEIC and HEIF");extension=format[0];mime=format[1];
            NSDictionary *properties=CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(source,0,nullptr));
            width=[properties[(id)kCGImagePropertyPixelWidth] unsignedLongLongValue];height=[properties[(id)kCGImagePropertyPixelHeight] unsignedLongLongValue];
            require(width>0&&height>0&&width<=16384&&height<=16384&&width*height<=maxPixels,"Image exceeds 16,384 pixels per edge or 40 megapixels");
        }catch(...){if(source)CFRelease(source);source=nullptr;throw;}
    }
    ~Source(){if(source)CFRelease(source);}
    NSData *render(size_t dimension, bool png) {
        NSDictionary *options=@{(id)kCGImageSourceCreateThumbnailFromImageAlways:@YES,(id)kCGImageSourceCreateThumbnailWithTransform:@YES,(id)kCGImageSourceThumbnailMaxPixelSize:@(dimension),(id)kCGImageSourceShouldCacheImmediately:@YES};
        CGImageRef image=CGImageSourceCreateThumbnailAtIndex(source,0,(__bridge CFDictionaryRef)options);
        require(image!=nullptr,"Image decoding failed");
        NSMutableData *data=[NSMutableData data];auto dest=CGImageDestinationCreateWithData((__bridge CFMutableDataRef)data,png?CFSTR("public.png"):CFSTR("public.jpeg"),1,nullptr);
        if(!dest){CGImageRelease(image);throw std::runtime_error("Image encoder unavailable");}
        CGImageDestinationAddImage(dest,image,(__bridge CFDictionaryRef)@{(id)kCGImageDestinationLossyCompressionQuality:@0.85});
        bool ok=CGImageDestinationFinalize(dest);CFRelease(dest);CGImageRelease(image);require(ok,"Image encoding failed");return data;
    }
};
void writeBytes(const Path &path,NSData *data) {
    auto temp=path.string()+"."+uuid()+".part";
    int fd=open(temp.c_str(),O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC|O_NOFOLLOW,0600);require(fd>=0,"Cannot create image file");
    bool ok=true;size_t offset=0;
    while(offset<data.length){auto n=write(fd,(const char*)data.bytes+offset,data.length-offset);if(n<=0){ok=false;break;}offset+=n;}
    ok=fsync(fd)==0&&ok;ok=close(fd)==0&&ok;
    if(!ok||rename(temp.c_str(),path.c_str())){fs::remove(temp);throw std::runtime_error("Image write failed");}
    int dir=open(path.parent_path().c_str(),O_RDONLY|O_DIRECTORY);require(dir>=0,"Image directory unavailable");ok=fsync(dir)==0;close(dir);require(ok,"Image directory flush failed");
}
NSDictionary *project(const Path &root,Catalog &c,NSString *identifier) {
    idString(identifier);
    for(NSDictionary *p in portable(root,"projects-v1.json")[@"projects"])if([p[@"id"] isEqual:identifier])return p;
    Statement q(c.db,"SELECT json FROM recordings WHERE project=? LIMIT 1");q.bind(1,identifier);
    if(q.next()){auto r=[NSJSONSerialization JSONObjectWithData:[q.text(0) dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];return @{@"id":identifier,@"name":string(r[@"projectName"])};}
    throw std::runtime_error("Project is unavailable; create or select a project first");
}
NSDictionary *target(const Path &root,Catalog &c,id supplied,bool validate=true) {
    require([supplied isKindOfClass:NSDictionary.class],"Choose an attachment context first");
    NSString *type=string(supplied[@"type"]),*identifier=string(supplied[@"id"]),*recording=string(supplied[@"recordingId"]);
    require([@[@"project",@"recording",@"marker",@"idea",@"library"] containsObject:type] && identifier.length>0 && identifier.length<=128,"Invalid attachment target");
    NSMutableDictionary *link=[@{@"type":type,@"id":identifier,@"recordingId":recording,@"timingProvenance":@"none"} mutableCopy];
    if([type isEqual:@"library"]){link[@"label"]=@"Recent";link[@"recordingId"]=@"";}
    else if([type isEqual:@"project"]){if(validate)link[@"label"]=project(root,c,identifier)[@"name"];}
    else {
        if([type isEqual:@"recording"]) recording=identifier;
        idString(recording);link[@"recordingId"]=recording;
        if(validate){auto path=resolve(c,root,recording);auto info=inspect(path);
            if([type isEqual:@"marker"]){bool found=false;for(const auto &marker:namedMarkers(path,0,SIZE_MAX))if(marker.uuid==utf(identifier)){link[@"tapeFrame"]=@(marker.frame);link[@"timingProvenance"]=@"exact marker frame";link[@"label"]=ns(marker.name);found=true;}require(found,"Marker is unavailable");}
            else if([type isEqual:@"idea"]){bool found=false;for(const auto &idea:readIdeas(path))if(idea.id==utf(identifier)){link[@"tapeFrame"]=@(idea.range.first);link[@"timingProvenance"]=@"exact Idea start frame";link[@"label"]=ns(idea.title);found=true;}require(found,"Idea is unavailable");}
            else link[@"label"]=ns(info.track);
            if(link[@"tapeFrame"])link[@"timingState"]=[link[@"tapeFrame"] longLongValue]<=info.frames?@"committed":@"pending";
        }
    }
    return link;
}
bool sameTarget(NSDictionary *a,NSDictionary *b){return [a[@"type"] isEqual:b[@"type"]]&&[a[@"id"] isEqual:b[@"id"]]&&[string(a[@"recordingId"]) isEqual:string(b[@"recordingId"])];}
NSDictionary *load(const Path &path){
    auto d=read(path);require([d[@"version"] intValue]==1,"Unsupported image metadata version");idString(d[@"id"]);
    for(NSString *key in @[@"filename",@"title",@"caption",@"notes",@"sha256",@"mime",@"source",@"createdUTC",@"updatedUTC"])require([d[key] isKindOfClass:NSString.class],"Invalid image metadata");
    require([d[@"links"] isKindOfClass:NSArray.class]&&[d[@"tags"] isKindOfClass:NSArray.class],"Invalid image links or tags");
    for(id tag in d[@"tags"])require([tag isKindOfClass:NSString.class],"Invalid image tag");
    for(id link in d[@"links"])require([link isKindOfClass:NSDictionary.class],"Invalid image link");
    return d;
}
Path original(const Path &root,const Path &meta,NSDictionary *d){
    Path relative(utf(string(d[@"filename"])));require(relative==relative.filename()&&relative!=".."&&relative!="."&&!relative.empty(),"Unsafe original image filename");
    return inside(root,meta.parent_path()/relative);
}
void index(const Path &root,Catalog &c,const Path &meta,NSDictionary *d){
    auto file=original(root,meta,d);bool missing=!fs::is_regular_file(file);
    NSString *relative=ns(file.lexically_relative(root).string());
    auto data=encode(d);NSString *json=[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    c.exec("BEGIN IMMEDIATE");try{
        Statement q(c.db,"INSERT INTO images(id,metadata_path,relative_path,created_at,updated_at,title,caption,width,height,size_bytes,sha256,mime_type,thumbnail_path,source_type,json,missing) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET metadata_path=excluded.metadata_path,relative_path=excluded.relative_path,created_at=excluded.created_at,updated_at=excluded.updated_at,title=excluded.title,caption=excluded.caption,width=excluded.width,height=excluded.height,size_bytes=excluded.size_bytes,sha256=excluded.sha256,mime_type=excluded.mime_type,thumbnail_path=excluded.thumbnail_path,source_type=excluded.source_type,json=excluded.json,missing=excluded.missing");
        q.bind(1,d[@"id"]);q.bind(2,ns(meta.lexically_relative(root).string()));q.bind(3,relative);q.bind(4,d[@"createdUTC"]);q.bind(5,d[@"updatedUTC"]);q.bind(6,d[@"title"]);q.bind(7,d[@"caption"]);sqlite3_bind_int64(q.stmt,8,[d[@"width"] longLongValue]);sqlite3_bind_int64(q.stmt,9,[d[@"height"] longLongValue]);sqlite3_bind_int64(q.stmt,10,[d[@"bytes"] longLongValue]);q.bind(11,d[@"sha256"]);q.bind(12,d[@"mime"]);q.bind(13,ns((meta.parent_path()/"thumb.jpg").lexically_relative(root).string()));q.bind(14,d[@"source"]);q.bind(15,json);sqlite3_bind_int(q.stmt,16,missing);q.next();
        for(const char *sql:{"DELETE FROM image_links WHERE image_id=?","DELETE FROM image_tags WHERE image_id=?","DELETE FROM image_search WHERE id=?"}){Statement remove(c.db,sql);remove.bind(1,d[@"id"]);remove.next();}
        NSMutableArray *terms=[NSMutableArray arrayWithArray:@[d[@"title"],d[@"caption"],d[@"notes"],string(d[@"sourceApplication"]),[d[@"tags"] componentsJoinedByString:@" "]]];
        for(NSDictionary *link in d[@"links"]){auto validated=target(root,c,link,false);Statement l(c.db,"INSERT INTO image_links(id,image_id,target_type,target_id,recording_id,tape_frame,timing_provenance,created_at) VALUES(?,?,?,?,?,?,?,?)");l.bind(1,string(link[@"linkId"]));l.bind(2,d[@"id"]);l.bind(3,validated[@"type"]);l.bind(4,validated[@"id"]);l.bind(5,validated[@"recordingId"]);if(link[@"tapeFrame"])sqlite3_bind_int64(l.stmt,6,[link[@"tapeFrame"] longLongValue]);else sqlite3_bind_null(l.stmt,6);l.bind(7,string(link[@"timingProvenance"]));l.bind(8,string(link[@"createdUTC"]));l.next();
            if([link[@"type"] isEqual:@"project"])try{[terms addObject:string(project(root,c,link[@"id"])[@"name"])];}catch(...){}
            else {Statement p(c.db,"SELECT json FROM recordings WHERE id=?");p.bind(1,string(link[@"recordingId"]));if(p.next()){auto r=[NSJSONSerialization JSONObjectWithData:[p.text(0) dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];[terms addObject:string(r[@"projectName"])];}}
        }
        for(NSString *tag in d[@"tags"]){Statement t(c.db,"INSERT OR IGNORE INTO image_tags(image_id,tag) VALUES(?,?)");t.bind(1,d[@"id"]);t.bind(2,tag);t.next();}
        Statement f(c.db,"INSERT INTO image_search(id,text) VALUES(?,?)");f.bind(1,d[@"id"]);f.bind(2,[terms componentsJoinedByString:@" "]);f.next();c.exec("COMMIT");
    }catch(...){c.exec("ROLLBACK");throw;}
}
Path locate(const Path &root,Catalog &c,NSString *identifier){idString(identifier);Statement q(c.db,"SELECT metadata_path FROM images WHERE id=?");q.bind(1,identifier);require(q.next(),"Image is not indexed; refresh the library");auto path=inside(root,root/utf(q.text(0)));require([load(path)[@"id"] isEqual:identifier],"Image identity changed");return path;}
NSDictionary *present(const Path &root,Catalog &c,const Path &path,NSDictionary *d){
    NSMutableDictionary *out=[d mutableCopy];auto file=original(root,path,d);out[@"missing"]=@(!fs::is_regular_file(file));
    NSMutableArray *links=[NSMutableArray array];for(NSDictionary *link in d[@"links"]){NSMutableDictionary *copy=[link mutableCopy];try{auto current=target(root,c,link);copy[@"available"]=@YES;copy[@"label"]=current[@"label"]?:@"";if(current[@"tapeFrame"])copy[@"currentTapeFrame"]=current[@"tapeFrame"];if(current[@"timingState"])copy[@"timingState"]=current[@"timingState"];}catch(...){copy[@"available"]=@NO;}[links addObject:copy];}out[@"links"]=links;return out;
}
NSDictionary *import(const Path &root,Catalog &c,NSDictionary *args,NSString *forcedId=nil){
    auto link=target(root,c,args[@"target"]);Path owner;
    if([link[@"type"] isEqual:@"library"])owner=root/"LibraryMetadata"/"Recent"/"Images";
    else if([link[@"type"] isEqual:@"project"])owner=root/"LibraryMetadata"/"Projects"/utf(link[@"id"])/"Images";
    else owner=resolve(c,root,link[@"recordingId"])/"Media"/"Attachments-v1";
    inside(root,owner);fs::create_directories(owner);
    std::unique_ptr<Lock> tapeLease;if(![link[@"type"] isEqual:@"project"]&&![link[@"type"] isEqual:@"library"])tapeLease=std::make_unique<Lock>(resolve(c,root,link[@"recordingId"]),true);
    NSString *sourcePath=string(args[@"path"]);require(sourcePath.length>0,"Native import source is required");Path source(utf(sourcePath));
    require(fs::is_regular_file(source)&&fs::file_size(source)<=maxBytes,"Image is unavailable or larger than 100 MiB");
    NSData *bytes=[NSData dataWithContentsOfFile:sourcePath options:NSDataReadingMappedIfSafe error:nil];Source image(bytes);
    require(fs::space(owner).available>bytes.length+image.width*image.height*5+(512ull<<20),"Insufficient image import space and recording reserve");
    NSString *extension=image.extension,*mime=image.mime;bool stripped=[args[@"stripMetadata"] boolValue];
    if(stripped){bytes=image.render(std::max(image.width,image.height),true);extension=@"png";mime=@"image/png";}
    NSString *identifier=forcedId?:ns(uuid());auto folder=owner/utf(identifier);require(!fs::exists(folder),"Image identity already exists");
    auto staging=owner/(".import-"+uuid());fs::create_directory(staging);bool published=false;
    try {
        NSString *filename=[@"original." stringByAppendingString:extension];writeBytes(staging/utf(filename),bytes);
        Source verify([NSData dataWithContentsOfFile:ns((staging/utf(filename)).string())]);
        writeBytes(staging/"thumb-small.jpg",verify.render(192,false));writeBytes(staging/"thumb.jpg",verify.render(512,false));
        NSMutableDictionary *association=[link mutableCopy];association[@"linkId"]=ns(uuid());association[@"createdUTC"]=now();
        NSMutableDictionary *d=[@{@"version":@1,@"id":identifier,@"revision":@1,@"filename":filename,@"originalFilename":args[@"originalFilename"]?:ns(source.filename().string()),@"source":args[@"source"]?:@"file import",@"createdUTC":now(),@"updatedUTC":now(),@"width":@(verify.width),@"height":@(verify.height),@"mime":mime,@"bytes":@(bytes.length),@"sha256":hash(bytes),@"title":[string(args[@"originalFilename"]?:ns(source.filename().string())) stringByDeletingPathExtension],@"caption":@"",@"notes":@"",@"tags":@[],@"links":@[association],@"metadataStripped":@(stripped)} mutableCopy];
        for(NSString *key in @[@"capturedAt",@"sourceApplication",@"sourceWindowTitle",@"legacyAssetId"])if([args[key] isKindOfClass:NSString.class])d[key]=args[key];
        // Additive keyframe provenance from trusted native code. Keep string `source` for older readers.
        if([args[@"keyframeSource"] isKindOfClass:NSDictionary.class])d[@"keyframeSource"]=args[@"keyframeSource"];
        if([args[@"caption"] isKindOfClass:NSString.class])d[@"caption"]=args[@"caption"];
        if([args[@"title"] isKindOfClass:NSString.class])d[@"title"]=args[@"title"];
        durableWrite(staging/"image-v1.json",d);fs::rename(staging,folder);published=true;
        int fd=open(owner.c_str(),O_RDONLY|O_DIRECTORY);require(fd>=0,"Image owner unavailable");bool ok=fsync(fd)==0;close(fd);require(ok,"Image publication flush failed");
        index(root,c,folder/"image-v1.json",d);return present(root,c,folder/"image-v1.json",d);
    }catch(...){if(!published)fs::remove_all(staging);throw;}
}
NSArray *rebuild(const Path &root,Catalog &c){
    Lock lock(root/".images.lock");NSMutableArray *errors=[NSMutableArray array];std::vector<Path> metadataPaths;std::map<std::string,int> occurrences;
    std::vector<Path> owners;if(fs::is_directory(root/"LibraryMetadata"/"Projects"))owners.push_back(root/"LibraryMetadata"/"Projects");
    if(fs::is_directory(root/"LibraryMetadata"/"Recent"))owners.push_back(root/"LibraryMetadata"/"Recent");
    for(const auto &entry:fs::directory_iterator(root))if(entry.is_directory()&&!entry.is_symlink()&&fs::exists(entry.path()/"recording.json")) {
        auto attachments=entry.path()/"Media"/"Attachments-v1";if(fs::is_directory(attachments))owners.push_back(attachments);
        // Import legacy still snapshots additively, retaining original IDs/files/sidecars and timing provenance.
        auto media=entry.path()/"Media";if(!fs::is_directory(media))continue;
        for(const auto &old:fs::directory_iterator(media))if(old.path().extension()==".json"&&!old.is_symlink())try{
            auto legacy=read(old.path());if(![legacy[@"kind"] isEqual:@"snapshot"])continue;
            NSString *identifier=idString(legacy[@"id"]);if([read(root/"image-tombstones-v1.json",true)[@"ids"] containsObject:identifier])continue;auto destination=attachments/utf(identifier)/"image-v1.json";if(fs::exists(destination))continue;
            auto source=inside(root,media/utf(string(legacy[@"file"])));NSString *tape=string(read(entry.path()/"recording.json")[@"recording"]);
            NSMutableDictionary *args=[@{@"target":@{@"type":@"recording",@"id":tape},@"path":ns(source.string()),@"source":@"legacy screenshot",@"legacyAssetId":identifier,@"sourceApplication":string(legacy[@"application"]),@"sourceWindowTitle":string(legacy[@"source"])} mutableCopy];
            auto imported=import(root,c,args,identifier);NSMutableDictionary *d=[load(destination) mutableCopy];
            if([legacy[@"frame"] isKindOfClass:NSNumber.class]){NSMutableDictionary *l=[d[@"links"][0] mutableCopy];l[@"tapeFrame"]=legacy[@"frame"];l[@"timingProvenance"]=@"legacy capture clock map";l[@"timingState"]=@"committed";d[@"links"]=@[l];}
            else {d[@"timingState"]=@"unresolved";if(legacy[@"capturedHost"])d[@"capturedHost"]=legacy[@"capturedHost"];}
            if(legacy[@"created"])d[@"createdUTC"]=legacy[@"created"];durableWrite(destination,d);index(root,c,destination,d);(void)imported;
            if(std::find(owners.begin(),owners.end(),attachments)==owners.end())owners.push_back(attachments);
        }catch(const std::exception &e){[errors addObject:@{@"folder":ns(old.path().string()),@"error":ns(e.what())}];}
    }
    for(const auto &owner:owners)for(fs::recursive_directory_iterator it(owner),end;it!=end;++it){if(it->is_symlink()){if(it->is_directory())it.disable_recursion_pending();continue;}if(it->is_directory()&&it->path().filename().string().starts_with(".")){it.disable_recursion_pending();continue;}if(it->path().filename()=="image-v1.json")try{auto d=load(it->path());metadataPaths.push_back(it->path());++occurrences[utf(d[@"id"])];}catch(const std::exception&e){[errors addObject:@{@"folder":ns(it->path().string()),@"error":ns(e.what())}];}}
    for(const auto &path:metadataPaths)try{auto d=load(path);require(occurrences[utf(d[@"id"])]==1,"Duplicate image UUID; ambiguous copies not indexed");index(root,c,path,d);}catch(const std::exception&e){[errors addObject:@{@"folder":ns(path.string()),@"error":ns(e.what())}];}
    Statement q(c.db,"SELECT id,metadata_path,relative_path FROM images");NSMutableArray *missing=[NSMutableArray array];while(q.next())if(!fs::exists(root/utf(q.text(1)))||!fs::exists(root/utf(q.text(2))))[missing addObject:q.text(0)];
    for(NSString *identifier in missing){Statement update(c.db,"UPDATE images SET missing=1 WHERE id=?");update.bind(1,identifier);update.next();}
    return errors;
}
NSDictionary *handle(const Path &root,Catalog &c,NSString *op,NSDictionary *a){
    NSSet *operations=[NSSet setWithArray:@[@"importImageFile",@"listImages",@"getImage",@"updateImageMetadata",@"linkImage",@"unlinkImage",@"deleteImage",@"imageFile",@"imageStorageStatistics",@"repairImageFile",@"getImageCanvas",@"saveImageCanvas"]];if(![operations containsObject:op])return nil;
    if([op isEqual:@"imageStorageStatistics"]){Statement q(c.db,"SELECT count(*),coalesce(sum(size_bytes),0),coalesce(sum(missing),0) FROM images");q.next();uint64_t caches=0;Statement paths(c.db,"SELECT metadata_path FROM images");while(paths.next()){auto folder=inside(root,root/utf(paths.text(0))).parent_path();for(const char *name:{"thumb-small.jpg","thumb.jpg","display.png"}){std::error_code ec;auto size=fs::file_size(folder/name,ec);if(!ec)caches+=size;}}return @{@"count":@(sqlite3_column_int64(q.stmt,0)),@"originalBytes":@(sqlite3_column_int64(q.stmt,1)),@"missing":@(sqlite3_column_int64(q.stmt,2)),@"cacheBytes":@(caches)};}
    if([op isEqual:@"listImages"]){
        NSString *query=[string(a[@"query"]) stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];NSDictionary *scope=a[@"target"]?target(root,c,a[@"target"],false):nil;
        NSString *relatedRecording=[a[@"relatedRecording"] boolValue]?string(a[@"recordingId"]):@"";
        std::string sql="SELECT DISTINCT i.json,i.missing FROM images i WHERE 1=1";
        if(relatedRecording.length)sql+=" AND i.id IN (SELECT image_id FROM image_links WHERE recording_id=?)";
        else if(scope)sql+=" AND i.id IN (SELECT image_id FROM image_links WHERE target_type=? AND target_id=? AND recording_id=?)";
        if(query.length)sql+=" AND i.id IN (SELECT id FROM image_search WHERE image_search MATCH ?)";
        sql+=" ORDER BY i.created_at DESC,i.id LIMIT 200 OFFSET ?";Statement q(c.db,sql.c_str());int n=1;
        if(relatedRecording.length)q.bind(n++,relatedRecording);
        else if(scope){q.bind(n++,scope[@"type"]);q.bind(n++,scope[@"id"]);q.bind(n++,scope[@"recordingId"]);}
        if(query.length){NSMutableArray *terms=[NSMutableArray array];for(NSString *term in [query componentsSeparatedByCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet])if(term.length)[terms addObject:[NSString stringWithFormat:@"\"%@\"",[term stringByReplacingOccurrencesOfString:@"\"" withString:@"\"\""]]];q.bind(n++,[terms componentsJoinedByString:@" AND "]);}
        sqlite3_bind_int(q.stmt,n,std::max(0,[a[@"offset"] intValue]));NSMutableArray *images=[NSMutableArray array];while(q.next()){NSMutableDictionary *d=[[NSJSONSerialization JSONObjectWithData:[q.text(0) dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil] mutableCopy];d[@"missing"]=@(sqlite3_column_int(q.stmt,1));[images addObject:d];}return @{@"images":images};
    }
    Lock lock(root/".images.lock");
    if([op isEqual:@"importImageFile"])return @{@"image":import(root,c,a)};
    if([op isEqual:@"getImage"]){
        idString(a[@"id"]);Statement cached(c.db,"SELECT metadata_path,json FROM images WHERE id=?");cached.bind(1,a[@"id"]);
        if(cached.next()&&!fs::is_regular_file(inside(root,root/utf(cached.text(0))))){
            NSMutableDictionary *missing=[[NSJSONSerialization JSONObjectWithData:[cached.text(1) dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil] mutableCopy];
            missing[@"missing"]=@YES;missing[@"metadataMissing"]=@YES;return @{@"image":missing};
        }
    }
    auto path=locate(root,c,string(a[@"id"]));NSMutableDictionary *d=[load(path) mutableCopy];
    auto file=original(root,path,d);
    std::unique_ptr<Lock> tapeLease;auto relative=path.lexically_relative(root);if(relative.begin()!=relative.end()){auto owner=root/ *relative.begin();if(fs::exists(owner/"recording.json"))tapeLease=std::make_unique<Lock>(owner,true);}
    if([op isEqual:@"getImage"]){
        NSMutableDictionary *image=[present(root,c,path,d) mutableCopy];
        auto canvasPath=path.parent_path()/"canvas-v1.json";
        if(fs::is_regular_file(canvasPath))image[@"canvas"]=read(canvasPath);
        return @{@"image":image};
    }
    if([op isEqual:@"getImageCanvas"]){
        auto canvasPath=path.parent_path()/"canvas-v1.json";
        return @{@"canvas":read(canvasPath,true),@"revision":d[@"revision"]};
    }
    if([op isEqual:@"saveImageCanvas"]){
        require(a[@"revision"]&&[a[@"revision"] longLongValue]==[d[@"revision"] longLongValue],"Image changed; reload before saving the canvas");
        NSDictionary *canvas=a[@"canvas"];require([canvas isKindOfClass:NSDictionary.class],"Missing canvas document");
        require([canvas[@"version"] intValue]==1,"Unsupported canvas version");
        require([canvas[@"objects"] isKindOfClass:NSArray.class]&&[canvas[@"objects"] count]<=500,"Invalid canvas objects");
        NSMutableDictionary *document=[canvas mutableCopy];
        document[@"version"]=@1;document[@"updatedUTC"]=now();document[@"imageId"]=d[@"id"];
        durableWrite(path.parent_path()/"canvas-v1.json",document);
        return @{@"canvas":document,@"revision":d[@"revision"]};
    }
    if([op isEqual:@"repairImageFile"]){
        require(a[@"revision"]&&[a[@"revision"] longLongValue]==[d[@"revision"] longLongValue],"Image changed; reload before repairing");
        Path source(utf(string(a[@"path"])));require(fs::is_regular_file(source)&&fs::file_size(source)<=maxBytes,"Repair source is unavailable or too large");
        NSData *data=[NSData dataWithContentsOfFile:ns(source.string())];Source check(data);require([hash(data) isEqual:d[@"sha256"]],"This is not the original image: SHA-256 does not match");
        require(fs::space(path.parent_path()).available>data.length+(512ull<<20),"Insufficient space to restore image");writeBytes(file,data);index(root,c,path,d);return @{@"image":present(root,c,path,d)};
    }
    if([op isEqual:@"imageFile"]){
        require(fs::is_regular_file(file),"Original image is missing; restore the owning folder and refresh");
        NSString *variant=string(a[@"variant"]);require([@[@"original",@"thumbnail",@"small",@"display"] containsObject:variant],"Invalid image representation");
        if([variant isEqual:@"thumbnail"]||[variant isEqual:@"small"]){auto cached=inside(root,path.parent_path()/([variant isEqual:@"small"]?"thumb-small.jpg":"thumb.jpg"));if(fs::is_regular_file(cached))return @{@"path":ns(cached.string()),@"mime":@"image/jpeg"};}
        require(fs::file_size(file)<=maxBytes,"Original image exceeds size limit");
        auto data=[NSData dataWithContentsOfFile:ns(file.string()) options:NSDataReadingMappedIfSafe error:nil];require([hash(data) isEqual:d[@"sha256"]],"Image integrity check failed; original file changed");
        auto output=file;NSString *mime=d[@"mime"];
        if(![variant isEqual:@"original"]){bool full=[variant isEqual:@"display"];output=path.parent_path()/(full?"display.png":[variant isEqual:@"small"]?"thumb-small.jpg":"thumb.jpg");mime=full?@"image/png":@"image/jpeg";inside(root,output);if(!fs::is_regular_file(output)){Source source(data);writeBytes(output,source.render(full?std::max(source.width,source.height):[variant isEqual:@"small"]?192:512,full));}}
        return @{@"path":ns(output.string()),@"mime":mime};
    }
    require(a[@"revision"]&&[a[@"revision"] longLongValue]==[d[@"revision"] longLongValue],"Image changed in another window; reload before saving");
    if([op isEqual:@"deleteImage"]){require([a[@"confirmed"] boolValue],"Confirm moving this image and all its associations to Trash");if(d[@"legacyAssetId"]){auto tombstones=[read(root/"image-tombstones-v1.json",true) mutableCopy]?:[NSMutableDictionary dictionary];auto ids=[tombstones[@"ids"] mutableCopy]?:[NSMutableArray array];if(![ids containsObject:d[@"id"]])[ids addObject:d[@"id"]];tombstones[@"version"]=@1;tombstones[@"ids"]=ids;durableWrite(root/"image-tombstones-v1.json",tombstones);}
        NSError *error=nil;require([[NSFileManager defaultManager] trashItemAtURL:[NSURL fileURLWithPath:ns(path.parent_path().string())] resultingItemURL:nil error:&error],"Could not move image to Trash");Statement remove(c.db,"DELETE FROM images WHERE id=?");remove.bind(1,d[@"id"]);remove.next();Statement search(c.db,"DELETE FROM image_search WHERE id=?");search.bind(1,d[@"id"]);search.next();return @{@"trashed":@YES};}
    if([op isEqual:@"updateImageMetadata"]){NSDictionary *patch=a[@"patch"];require([patch isKindOfClass:NSDictionary.class],"Missing image metadata patch");for(NSString *key in patch){id value=patch[key];if([@[@"title",@"caption",@"notes"] containsObject:key])require([value isKindOfClass:NSString.class]&&[value length]<=100000,"Invalid image text");else if([key isEqual:@"tags"]){require([value isKindOfClass:NSArray.class]&&[value count]<=100,"Invalid image tags");for(id tag in value)require([tag isKindOfClass:NSString.class]&&[tag length]<=256,"Invalid tag");}else throw std::runtime_error("Unsupported image metadata field");d[key]=value;}}
    else {NSDictionary *link=target(root,c,a[@"target"],[op isEqual:@"linkImage"]);NSMutableArray *links=[d[@"links"] mutableCopy];NSUInteger found=[links indexOfObjectPassingTest:^BOOL(NSDictionary *candidate,NSUInteger,BOOL*){return sameTarget(link,candidate);}];if([op isEqual:@"unlinkImage"]){require(found!=NSNotFound,"Image is not linked to this context");[links removeObjectAtIndex:found];}else if(found==NSNotFound){NSMutableDictionary *addition=[link mutableCopy];addition[@"linkId"]=ns(uuid());addition[@"createdUTC"]=now();[links addObject:addition];}d[@"links"]=links;}
    d[@"revision"]=@([d[@"revision"] longLongValue]+1);d[@"updatedUTC"]=now();durableWrite(path,d);index(root,c,path,d);return @{@"image":present(root,c,path,d)};
}
} // namespace imageAttachments
