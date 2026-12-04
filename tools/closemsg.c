/* closemsg.c - 向 AwakeTrayWnd 隐藏窗口投递 WM_CLOSE，实证退出路径
 * 用法: closemsg ；配合 tasklist 验证进程是否退出
 */
#include <windows.h>
#include <stdio.h>

int main(void)
{
    HWND h = FindWindowW(L"AwakeTrayWnd", NULL);
    if (!h)
    {
        printf("window NOT FOUND\n");
        return 1;
    }
    PostMessageW(h, WM_CLOSE, 0, 0);
    printf("WM_CLOSE sent to hwnd=%p\n", (void *)h);
    return 0;
}
