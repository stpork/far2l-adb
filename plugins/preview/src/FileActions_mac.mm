#include "FileActions.h"
#import <Foundation/Foundation.h>

bool PreviewMoveToMacTrash(const std::string &path, std::string &error)
{
	@autoreleasepool {
		// Use the filesystem path directly. Quotes and backslashes are filename data.
		NSURL *url = [NSURL fileURLWithFileSystemRepresentation:path.c_str()
			isDirectory:NO relativeToURL:nil];
		if (!url) return false;

		NSError *failure = nil;
		if ([[NSFileManager defaultManager] trashItemAtURL:url resultingItemURL:nullptr error:&failure]) {
			return true;
		}
		if (const char *description = [[failure localizedDescription] UTF8String]) {
			error = description;
		}
		return false;
	}
}
