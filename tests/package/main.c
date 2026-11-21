#include <hashmap.h>

int main(void)
{
    struct hashmap *h = hm_create();
    if (h == NULL) {
        return 1;
    }

    int value = 0;
    int failed = hm_put(h, "package", 7) != HM_OK ||
                 hm_get(h, "package", &value) != HM_OK || value != 7 ||
                 hm_remove(h, "package") != HM_OK ||
                 hm_remove(h, "package") != HM_NOT_FOUND;
    hm_free(h);
    return failed;
}
