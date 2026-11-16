char *sketch_library_request(const char *root, const char *catalog, const char *request);
void sketch_library_free(char *);
char *sketch_catalog_path(const char *root);
void sketch_catalog_path_free(char *);

#include "StandaloneRecorderBridge.h"

#ifdef __OBJC__
#import "WorkspaceHost.h"
#endif
