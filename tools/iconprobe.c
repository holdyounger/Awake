/* iconprobe.c - 验证 exe 内嵌 icon 在托盘加载路径（LoadImageW）下的像素有效性
 * 用法: iconprobe <exe路径> ；输出各尺寸的像素统计，超半透明判定 FAIL
 */
#include <windows.h>
#include <stdio.h>

static int Probe(HMODULE h, int size)
{
    HICON ic = (HICON)LoadImageW(h, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                 size, size, LR_DEFAULTCOLOR);
    if (!ic) { printf("size %2d: LoadImage FAILED err=%u\n", size, GetLastError()); return 1; }
    ICONINFO ii;
    if (!GetIconInfo(ic, &ii)) { printf("size %2d: GetIconInfo FAILED\n", size); return 1; }
    BITMAP bm;
    if (!GetObjectW(ii.hbmColor, sizeof(bm), &bm)) { printf("size %2d: GetObject FAILED\n", size); return 1; }
    HDC dc = GetDC(NULL);
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = bm.bmWidth;
    bi.bmiHeader.biHeight = -bm.bmHeight;   /* top-down */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    static unsigned char buf[256*256*4];
    int rows = GetDIBits(dc, ii.hbmColor, 0, bm.bmHeight, buf, &bi, DIB_RGB_COLORS);
    ReleaseDC(NULL, dc);
    if (rows != bm.bmHeight) { printf("size %2d: GetDIBits FAILED rows=%d\n", size, rows); return 1; }
    {
        int n = bm.bmWidth * bm.bmHeight, opaque = 0;
        long r = 0, g = 0, b = 0;
        int i;
        for (i = 0; i < n; i++) {
            unsigned char a = buf[i*4+3];
            if (a > 16) {
                opaque++;
                b += buf[i*4]; g += buf[i*4+1]; r += buf[i*4+2];
            }
        }
        if (opaque) { r /= opaque; g /= opaque; b /= opaque; }
        printf("size %2d -> %dx%d px, opaque %d/%d (%.0f%%), avg RGB (%ld,%ld,%ld)\n",
               size, bm.bmWidth, bm.bmHeight, opaque, n,
               100.0 * opaque / n, r, g, b);
        DeleteObject(ii.hbmColor);
        DeleteObject(ii.hbmMask);
        DestroyIcon(ic);
        return (opaque * 2 < n) ? 1 : 0;    /* 透明过半视为异常 */
    }
}

int main(int argc, char **argv)
{
    wchar_t wpath[MAX_PATH];
    HMODULE h;
    int bad = 0;
    int sizes[5] = {16, 20, 24, 32, 48};
    int i;
    if (argc < 2) { printf("usage: iconprobe <exe>\n"); return 2; }
    MultiByteToWideChar(CP_ACP, 0, argv[1], -1, wpath, MAX_PATH);
    h = LoadLibraryExW(wpath, NULL, LOAD_LIBRARY_AS_DATAFILE);
    if (!h) { printf("LoadLibraryEx FAILED err=%u\n", GetLastError()); return 2; }
    for (i = 0; i < 5; i++) bad |= Probe(h, sizes[i]);
    FreeLibrary(h);
    printf(bad ? "PROBE: FAIL\n" : "PROBE: OK\n");
    return bad;
}
