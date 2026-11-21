#include <hashmap.h>

int main()
{
    struct hashmap *h = hm_create();
    if (h == nullptr) {
        return 1;
    }

    int value = 0;
    bool failed = hm_put(h, "cpp-package", 11) != HM_OK ||
                  hm_get(h, "cpp-package", &value) != HM_OK || value != 11 ||
                  hm_remove(h, "cpp-package") != HM_OK;
    hm_free(h);
    return failed ? 1 : 0;
}
