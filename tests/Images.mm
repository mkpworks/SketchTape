#include "Library.h"
#include "Storage.h"
#include "MarkerEdits.h"
#include "Media.h"
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#import <CoreGraphics/CoreGraphics.h>
#include <sqlite3.h>
#include <fstream>
#include <iostream>
#include <future>
using namespace sketch;
namespace fs=std::filesystem;
void check(bool value,const char *message){if(!value)throw std::runtime_error(message);}
NSData *picture(CFStringRef type,size_t width=96,size_t height=48){
 auto space=CGColorSpaceCreateDeviceRGB();auto context=CGBitmapContextCreate(nullptr,width,height,8,width*4,space,kCGImageAlphaPremultipliedLast);CGColorSpaceRelease(space);check(context,"Image context");CGContextSetRGBFillColor(context,.1,.6,.3,1);CGContextFillRect(context,CGRectMake(0,0,width,height));auto image=CGBitmapContextCreateImage(context);CGContextRelease(context);
 NSMutableData *data=[NSMutableData data];auto destination=CGImageDestinationCreateWithData((__bridge CFMutableDataRef)data,type,1,nullptr);if(!destination){CGImageRelease(image);return nil;}CGImageDestinationAddImage(destination,image,nullptr);bool ok=CGImageDestinationFinalize(destination);CFRelease(destination);CGImageRelease(image);return ok?data:nil;
}
int main(){@autoreleasepool{
 auto root=fs::temp_directory_path()/("sketch-images-test-"+uuid());fs::create_directories(root);auto catalog=root/"Catalog"/"library.sqlite";
 auto call=[&](NSString *op,NSDictionary *args)->NSDictionary *{auto data=[NSJSONSerialization dataWithJSONObject:@{@"version":@1,@"operation":op,@"arguments":args} options:0 error:nil];auto out=libraryRequest(root,catalog,std::string((const char*)data.bytes,data.length));return [NSJSONSerialization JSONObjectWithData:[NSData dataWithBytes:out.data() length:out.size()] options:0 error:nil];};
 auto reject=[&](NSString *op,NSDictionary *args){bool rejected=false;try{call(op,args);}catch(...){rejected=true;}check(rejected,"Invalid operation was accepted");};
 try {
  auto project=call(@"saveProject",@{@"name":@"My Banana"})[@"project"];NSString *projectID=project[@"id"];
  NSDictionary *projectTarget=@{@"type":@"project",@"id":projectID};
  auto tape=root/"Take 07";fs::create_directory(tape);Settings settings;settings.projectId=[projectID UTF8String];settings.sessionLabel="My Banana";
  {Storage storage(tape,settings);float audio[512]{};storage.append(audio,256,{},false);storage.checkpoint(true);}
  auto info=inspect(tape);NSString *recordingID=[NSString stringWithUTF8String:info.id.c_str()];saveMarker(tape,64);auto marker=namedMarkers(tape,0,1).front();saveIdea(tape,{32,128},"Bass idea","synth",false);auto idea=readIdeas(tape).front();
  call(@"refresh",@{});
  NSDictionary *recordingTarget=@{@"type":@"recording",@"id":recordingID};NSDictionary *markerTarget=@{@"type":@"marker",@"id":[NSString stringWithUTF8String:marker.uuid.c_str()],@"recordingId":recordingID};NSDictionary *ideaTarget=@{@"type":@"idea",@"id":[NSString stringWithUTF8String:idea.id.c_str()],@"recordingId":recordingID};
  auto source=root/"合成器.png";NSData *png=picture(CFSTR("public.png"));check([png writeToFile:[NSString stringWithUTF8String:source.c_str()] atomically:YES],"PNG fixture");
  auto args=@{@"path":[NSString stringWithUTF8String:source.c_str()],@"originalFilename":@"合成器.png",@"target":projectTarget,@"source":@"paste"};
  auto imported=call(@"importImageFile",args)[@"image"];NSString *identifier=imported[@"id"];check([imported[@"width"] intValue]==96&&[imported[@"height"] intValue]==48,"Image dimensions");
  auto original=call(@"imageFile",@{@"id":identifier,@"variant":@"original"});Path stored([original[@"path"] UTF8String]);check([[NSData dataWithContentsOfFile:original[@"path"]] isEqual:png],"Original bytes changed");
  auto duplicate=call(@"importImageFile",args)[@"image"];check(![identifier isEqual:duplicate[@"id"]]&&[imported[@"sha256"] isEqual:duplicate[@"sha256"]],"Duplicate image was silently discarded");
  auto edited=call(@"updateImageMetadata",@{@"id":identifier,@"revision":imported[@"revision"],@"patch":@{@"caption":@"Great synth bass settings",@"tags":@[@"synth",@"compressor"]}})[@"image"];
  reject(@"updateImageMetadata",@{@"id":identifier,@"revision":@1,@"patch":@{@"title":@"stale"}});
  for(auto target:@[recordingTarget,markerTarget,ideaTarget])edited=call(@"linkImage",@{@"id":identifier,@"revision":edited[@"revision"],@"target":target})[@"image"];
  check([edited[@"links"] count]==4,"Multiple associations failed");check([edited[@"links"][2][@"tapeFrame"] longLongValue]==64,"Marker frame changed");
  edited=call(@"linkImage",@{@"id":identifier,@"revision":edited[@"revision"],@"target":markerTarget})[@"image"];check([edited[@"links"] count]==4,"Duplicate link added");
  edited=call(@"unlinkImage",@{@"id":identifier,@"revision":edited[@"revision"],@"target":projectTarget})[@"image"];check([edited[@"links"] count]==3&&fs::exists(stored),"Unlink deleted shared image");
  check([call(@"listImages",@{@"query":@"synth bass settings"})[@"images"] count]==1,"Caption search failed");check([call(@"listImages",@{@"target":markerTarget})[@"images"] count]==1,"Marker scope failed");
  auto thumb=call(@"imageFile",@{@"id":identifier,@"variant":@"thumbnail"});fs::remove([thumb[@"path"] UTF8String]);check(fs::exists([call(@"imageFile",@{@"id":identifier,@"variant":@"thumbnail"})[@"path"] UTF8String]),"Thumbnail not regenerated");
  auto display=call(@"imageFile",@{@"id":identifier,@"variant":@"display"});check(fs::exists([display[@"path"] UTF8String]),"Full-resolution viewer unavailable");
  fs::remove(stored);call(@"refresh",@{});check([call(@"getImage",@{@"id":identifier})[@"image"][@"missing"] boolValue],"Missing image appeared valid");
  reject(@"repairImageFile",@{@"id":identifier,@"revision":edited[@"revision"],@"path":@"/does-not-exist"});
  call(@"repairImageFile",@{@"id":identifier,@"revision":edited[@"revision"],@"path":[NSString stringWithUTF8String:source.c_str()]});check(fs::exists(stored),"Original repair failed");
  auto owned=call(@"importImageFile",@{@"target":recordingTarget,@"path":[NSString stringWithUTF8String:source.c_str()],@"source":@"file import"})[@"image"];NSString *ownedID=owned[@"id"];
  archiveLossless(tape,true);fs::rename(tape,root/"Renamed take");call(@"refresh",@{});check(![call(@"getImage",@{@"id":ownedID})[@"image"][@"missing"] boolValue],"Archive or relocation broke attachment");
  fs::remove(catalog);fs::remove(catalog.string()+"-wal");fs::remove(catalog.string()+"-shm");call(@"rebuild",@{});check([call(@"listImages",@{@"query":@"synth bass settings"})[@"images"] count]==1,"Rebuild lost image annotations");
  auto stats=call(@"imageStorageStatistics",@{});check([stats[@"count"] intValue]==3&&[stats[@"originalBytes"] unsignedLongLongValue]==png.length*3,"Shared associations double-counted storage");
  for(auto type:@[@"public.jpeg",@"public.tiff",@"public.heic"]){NSData *data=picture((__bridge CFStringRef)type);if(!data){std::cout<<"Optional image encoder unavailable: "<<[type UTF8String]<<"\n";continue;}auto file=root/"source-image";[data writeToFile:[NSString stringWithUTF8String:file.c_str()] atomically:YES];call(@"importImageFile",@{@"target":projectTarget,@"path":[NSString stringWithUTF8String:file.c_str()]});}
  auto bad=root/"bad.png";{std::ofstream f(bad);f<<"not an image";}reject(@"importImageFile",@{@"target":projectTarget,@"path":[NSString stringWithUTF8String:bad.c_str()]});
  fs::resize_file(bad,0);reject(@"importImageFile",@{@"target":projectTarget,@"path":[NSString stringWithUTF8String:bad.c_str()]});
  fs::resize_file(bad,101ull<<20);reject(@"importImageFile",@{@"target":projectTarget,@"path":[NSString stringWithUTF8String:bad.c_str()]});
  NSData *wide=picture(CFSTR("public.png"),20000,1);[wide writeToFile:[NSString stringWithUTF8String:bad.c_str()] atomically:YES];reject(@"importImageFile",@{@"target":projectTarget,@"path":[NSString stringWithUTF8String:bad.c_str()]});
  reject(@"importImageFile",@{@"target":@{@"type":@"project",@"id":@"../../escape"},@"path":[NSString stringWithUTF8String:source.c_str()]});
  reject(@"updateImageMetadata",@{@"id":identifier,@"revision":edited[@"revision"],@"patch":@{@"filename":@"../../escape"}});
  // Parallel readers must not acquire migration write transactions on an already migrated catalog.
  std::vector<std::future<void>> readers;
  for(int i=0;i<12;++i)readers.push_back(std::async(std::launch::async,[&]{@autoreleasepool{for(int j=0;j<10;++j)call(@"listImages",@{});}}));
  for(auto &reader:readers)reader.get();
  // Unlinking the final association retains the original until explicit deletion.
  auto loose=duplicate;loose=call(@"unlinkImage",@{@"id":loose[@"id"],@"revision":loose[@"revision"],@"target":projectTarget})[@"image"];
  check([loose[@"links"] count]==0,"Last unlink removed asset");call(@"imageFile",@{@"id":loose[@"id"],@"variant":@"original"});
  auto metadataPath=stored.parent_path()/"image-v1.json", backup=stored.parent_path()/"metadata-backup.json";
  fs::rename(metadataPath,backup);call(@"refresh",@{});check([call(@"getImage",@{@"id":identifier})[@"image"][@"metadataMissing"] boolValue],"Missing metadata not surfaced");fs::rename(backup,metadataPath);call(@"refresh",@{});
  // Existing companion snapshots keep their identity and timing. A portable tombstone prevents resurrection.
  auto legacyMedia=root/"Renamed take"/"Media";fs::create_directories(legacyMedia);NSString *legacyID=[NSString stringWithUTF8String:uuid().c_str()];
  auto legacyPNG=legacyMedia/([[legacyID stringByAppendingString:@".png"] UTF8String]);[png writeToFile:[NSString stringWithUTF8String:legacyPNG.c_str()] atomically:YES];
  NSDictionary *legacy=@{@"version":@1,@"id":legacyID,@"kind":@"snapshot",@"file":[legacyID stringByAppendingString:@".png"],@"frame":@64,@"created":@"2026-11-14T12:00:00Z"};
  auto legacyJSON=legacyMedia/([[legacyID stringByAppendingString:@".json"] UTF8String]);[[NSJSONSerialization dataWithJSONObject:legacy options:0 error:nil] writeToFile:[NSString stringWithUTF8String:legacyJSON.c_str()] atomically:YES];
  call(@"refresh",@{});auto migrated=call(@"getImage",@{@"id":legacyID})[@"image"];check([migrated[@"links"][0][@"tapeFrame"] intValue]==64,"Legacy timing lost");
  fs::remove_all(legacyMedia/"Attachments-v1"/[legacyID UTF8String]);
  NSDictionary *tombstones=@{@"version":@1,@"ids":@[legacyID]};[[NSJSONSerialization dataWithJSONObject:tombstones options:0 error:nil] writeToFile:[NSString stringWithUTF8String:(root/"image-tombstones-v1.json").c_str()] atomically:YES];
  call(@"refresh",@{});check(!fs::exists(legacyMedia/"Attachments-v1"/[legacyID UTF8String]),"Deleted legacy snapshot was reimported");check(fs::exists(legacyPNG),"Legacy original changed");
  // A complete library copy rebuilds independently from portable JSON.
  auto moved=root/"copied-library";fs::create_directories(moved);fs::copy(root/"LibraryMetadata",moved/"LibraryMetadata",fs::copy_options::recursive);fs::copy(root/"Renamed take",moved/"Renamed take",fs::copy_options::recursive);fs::copy(root/"projects-v1.json",moved/"projects-v1.json");fs::copy(root/"image-tombstones-v1.json",moved/"image-tombstones-v1.json");
  auto request=[&](const std::string &body){return libraryRequest(moved,moved/"catalog.sqlite",body);};request(R"({"version":1,"operation":"rebuild","arguments":{}})");check(request(R"({"version":1,"operation":"listImages","arguments":{"query":"synth bass settings"}})").find("Great synth bass settings")!=std::string::npos,"Portable copy lost annotations");
  sqlite3 *db=nullptr;check(sqlite3_open(catalog.c_str(),&db)==SQLITE_OK,"Inspect migration");sqlite3_stmt *version=nullptr;sqlite3_prepare_v2(db,"PRAGMA user_version",-1,&version,nullptr);sqlite3_step(version);check(sqlite3_column_int(version,0)>=2 && sqlite3_column_int(version,0)<=3,"Image migration not applied");sqlite3_finalize(version);sqlite3_close(db);
  fs::remove_all(root);std::cout<<"Images: formats, bounds, originals, captions/search, revisions, links, marker frames, repair, cache regeneration, archives, relocation, rebuild and storage passed\n";return 0;
 }catch(const std::exception &e){std::cerr<<e.what()<<"\n";fs::remove_all(root);return 1;}
}}
