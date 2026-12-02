#include "files.h"
#include "dialogs.h"
#include <windows.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <memory>

namespace px {
namespace {
void fail(const char* what,const Text& path,Text& error) {
    const auto code=GetLastError();
    error=what;
    error+=' ';
    error+=path;
    error+=" (Win32 ";
    error+=decimal(code);
    error+=')';
}
DWORD attributes(const Text& path,Text& error) {
    auto w=widePath(path,error);
    if (!error.empty()) return INVALID_FILE_ATTRIBUTES;
    auto attr=GetFileAttributesW(w.data());
    auto e=GetLastError();
    if (attr==INVALID_FILE_ATTRIBUTES && e!=ERROR_FILE_NOT_FOUND && e!=ERROR_PATH_NOT_FOUND)
        fail("Cannot inspect",path,error);
    return attr;
}
}
Text absolutePath(const Text& path,Text& error) {
    auto w=widePath(path,error);
    if (!error.empty()) return {};
    auto len=GetFullPathNameW(w.data(),0,nullptr,nullptr);
    Vector<wchar_t> buffer(len);
    auto used=len ? GetFullPathNameW(w.data(),len,buffer.data(),nullptr) : 0;
    if (!used || used>=len) {
        fail("Cannot resolve",path,error);
        return {};
    }
    auto normalized=narrowPath({buffer.data(),used},error);
    std::replace(normalized.begin(),normalized.end(),'\\','/');
    while (normalized.size()>3 && normalized.back()=='/') normalized.pop_back();
    return normalized;
}
Text joinPath(const Text& base,const Text& path,Text& error) {
    if (path.empty() || path[0]=='/' || path[0]=='\\' || (path.size()>1 && path[1]==':')) return absolutePath(path,error);
    return absolutePath(base+"/"+path,error);
}
Text fileName(const Text& path) { return path.substr(path.find_last_of("/\\")+1); }
Text parentPath(const Text& path) {
    auto end=path.rfind('/');
    if (end==path.npos) return {};
    if (end==2 && path[1]==':') ++end;
    return path.substr(0,end);
}
bool samePath(const Text& a,const Text& b,Text& error) {
    auto left=widePath(a,error), right=widePath(b,error);
    if (!error.empty()) return false;
    int cmp=CompareStringOrdinal(left.data(),-1,right.data(),-1,TRUE);
    if (!cmp) fail("Cannot compare",a,error);
    return cmp==CSTR_EQUAL;
}
Text relativePath(const Text& path,const Text& base,Text& error) {
    // Both operands are absolute. Never cross a drive or a UNC share with "..".
    size_t i=0,j=0,components=0;
    while (i<path.size() && j<base.size()) {
        auto a=path.find('/',i),b=base.find('/',j);
        if (!samePath(path.substr(i,a-i),base.substr(j,b-j),error)) break;
        i=a==path.npos ? path.size() : a+1;
        j=b==base.npos ? base.size() : b+1;
        ++components;
    }
    if (!error.empty()) return {};
    if (!components || (path.starts_with("//") && components<4)) return path;
    Text rel;
    while (j<base.size()) {
        rel+="../";
        auto next=base.find('/',j);
        if (next==base.npos) break;
        j=next+1;
    }
    rel+=path.substr(i);
    if (rel.ends_with('/')) rel.pop_back();
    return rel.empty()? "." : rel;
}
bool exists(const Text& path,Text& error) {
    return attributes(path,error)!=INVALID_FILE_ATTRIBUTES;
}
bool isDirectory(const Text& path,Text& error) {
    auto attr=attributes(path,error);
    return attr!=INVALID_FILE_ATTRIBUTES && (attr&FILE_ATTRIBUTE_DIRECTORY);
}
namespace {
void appendProblem(Text& diagnostics,const Text& problem) {
    if (problem.empty()) return;
    if (!diagnostics.empty()) diagnostics+='\n';
    diagnostics+=problem;
}
void enumerate(const Text& dir,bool recursive,const Text& exclude,Vector<Text>& files,Text& error) {
    auto pattern=widePath(dir+"/*",error);
    if (!error.empty()) return;
    WIN32_FIND_DATAW data{};
    struct Find { HANDLE h; ~Find(){if(h!=INVALID_HANDLE_VALUE) FindClose(h);} };
    Find search{FindFirstFileW(pattern.data(),&data)};
    if (search.h==INVALID_HANDLE_VALUE) {
        if (GetLastError()!=ERROR_FILE_NOT_FOUND) fail("Cannot list",dir,error);
        return;
    }
    do {
        std::wstring_view leaf=data.cFileName;
        if (leaf==L"." || leaf==L"..") continue;
        Text problem;
        auto path=joinPath(dir,narrowPath(leaf,problem),problem);
        if (problem.empty()) {
            if (!(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) files.push_back(std::move(path));
            else if (recursive && !(data.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) &&
                (exclude.empty() || !samePath(path,exclude,problem)) && problem.empty())
                enumerate(path,true,exclude,files,problem);
        }
        appendProblem(error,problem);
    } while (FindNextFileW(search.h,&data));
    if (GetLastError()!=ERROR_NO_MORE_FILES) {
        Text problem;
        fail("Cannot finish listing",dir,problem);
        appendProblem(error,problem);
    }
}
}
Vector<Text> listFiles(const Text& directory,Text& error,bool recursive,const Text& exclude) {
    Vector<Text> files;
    enumerate(directory,recursive,exclude,files,error);
    if (!recursive && !error.empty()) return {};
    std::sort(files.begin(),files.end());
    return files;
}
bool makeDirectory(const Text& path,Text& error) {
    auto w=widePath(path,error);
    if (!error.empty()) return false;
    if (CreateDirectoryW(w.data(),nullptr)) return true;
    if (GetLastError()==ERROR_ALREADY_EXISTS && isDirectory(path,error)) return false;
    if (error.empty()) fail("Cannot create directory",path,error);
    return false;
}
Text createStagingDirectory(const Text& out,Text& error) {
    for (auto tag=GetTickCount64(); error.empty(); ++tag) {
        auto candidate=out+"/paramex-stage-"+decimal(tag);
        if (makeDirectory(candidate,error)) return candidate;
    }
    return {};
}
bool makeDirectories(const Text& path,Text& error) {
    if (isDirectory(path,error)) return true;
    if (!error.empty()) return false;
    auto parent=parentPath(path);
    if (!parent.empty() && parent!=path && !makeDirectories(parent,error)) return false;
    makeDirectory(path,error);
    return error.empty();
}
bool flushFile(const Text& path,Text& error) {
    auto w=widePath(path,error);
    if (!error.empty()) return false;
    HANDLE file=CreateFileW(w.data(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if (file==INVALID_HANDLE_VALUE) {
        fail("Cannot open for flush",path,error);
        return false;
    }
    if (!FlushFileBuffers(file)) fail("Cannot flush",path,error);
    CloseHandle(file);
    return error.empty();
}
bool renameFile(const Text& from,const Text& to,Text& error) {
    auto src=widePath(from,error),dest=widePath(to,error);
    if (error.empty() && !MoveFileW(src.data(),dest.data())) fail("Cannot rename to",to,error);
    return error.empty();
}
PublicationLock::PublicationLock(const Text& directory,Text& error) : handle(INVALID_HANDLE_VALUE) {
    auto lock=widePath(directory+"/.paramex-publish.lock",error);
    if (!error.empty()) return;
    handle=CreateFileW(lock.data(),GENERIC_WRITE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    if (handle==INVALID_HANDLE_VALUE) fail("Cannot lock output directory",directory,error);
}
PublicationLock::~PublicationLock() { if (handle!=INVALID_HANDLE_VALUE) CloseHandle(handle); }
bool discardStaging(const Text& dir,Text& error) {
    // The staging area contains only flat generated files and its one backup directory.
    for (auto sub:{dir+"/previous",dir}) if (isDirectory(sub,error)) {
        for (auto& path:listFiles(sub,error)) {
            auto w=widePath(path,error);
            if (error.empty() && !DeleteFileW(w.data())) fail("Cannot remove",path,error);
            if (!error.empty()) return false;
        }
        auto w=widePath(sub,error);
        if (error.empty() && !RemoveDirectoryW(w.data())) fail("Cannot remove",sub,error);
    }
    return error.empty();
}
Text readBytes(const Text& path,Text& error) {
    auto w=widePath(path,error);
    if (!error.empty()) return {};
    FILE* raw=nullptr;
    if (auto code = _wfopen_s(&raw,w.data(),L"rb")) {
        error=(code == ENOENT ? "Cannot open missing file " : "Cannot open ") + path;
        return {};
    }
    std::unique_ptr<FILE,int(*)(FILE*)> file(raw,std::fclose);
    if (_fseeki64(raw,0,SEEK_END)) { error="Cannot seek "+path; return {}; }
    auto len=_ftelli64(raw);
    if (len<0 || _fseeki64(raw,0,SEEK_SET)) { error="Cannot measure "+path; return {}; }
    Text data(static_cast<size_t>(len),'\0');
    if (std::fread(data.data(),1,data.size(),raw)!=data.size()) { error="Short read "+path; return {}; }
    return data;
}
bool writeBytes(const Text& path,std::string_view bytes,Text& error) {
    auto w=widePath(path,error);
    if (!error.empty()) return false;
    FILE* raw=nullptr;
    if (_wfopen_s(&raw,w.data(),L"wb")) { error="Cannot create "+path; return false; }
    bool complete=std::fwrite(bytes.data(),1,bytes.size(),raw)==bytes.size();
    if (std::fclose(raw)!=0 || !complete) { error="Write failed "+path; return false; }
    return true;
}
}
