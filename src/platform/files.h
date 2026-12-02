#pragma once
#include "core/text.h"
#include <string_view>
#include "core/vector.h"
namespace px {
// Fallible operations preserve the first error. An empty result can be valid.
Text absolutePath(const Text& path,Text& error);
Text joinPath(const Text& base,const Text& path,Text& error);
Text parentPath(const Text& path);
Text fileName(const Text& path);
Text relativePath(const Text& path,const Text& base,Text& error);
bool samePath(const Text& a,const Text& b,Text& error);
bool isDirectory(const Text& path,Text& error);
bool exists(const Text& path,Text& error);
Vector<Text> listFiles(const Text& directory,Text& error,bool recursive=false,const Text& exclude={});
bool makeDirectory(const Text& path,Text& error);
bool makeDirectories(const Text& path,Text& error);
bool flushFile(const Text& path,Text& error);
bool renameFile(const Text& from,const Text& to,Text& error);
Text createStagingDirectory(const Text& out,Text& error);
bool discardStaging(const Text& directory,Text& error);
class PublicationLock {
public:
    PublicationLock(const Text& directory,Text& error);
    ~PublicationLock();
    PublicationLock(const PublicationLock&)=delete;
    PublicationLock& operator=(const PublicationLock&)=delete;
private:
    void* handle;
};
Text readBytes(const Text& path,Text& error);
bool writeBytes(const Text& path,std::string_view bytes,Text& error);
}
