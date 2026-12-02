// Included last in every portable translation unit by build-cpp.ps1.
#if defined(_WINDOWS_) || defined(_INC_WINDOWS) || defined(_WINDEF_) || defined(_WINNT_) || defined(__dwrite_h__) || defined(__d3d11_h__) || defined(_D2D1_H_)
#error Windows SDK headers are forbidden in the portable engine
#endif
