/* Local self-check: prints the issue-form URLs the addon builds. Not part of MapContrib.asi.
 * Build from the repo root (after build.bat, which leaves build\ViceHook.lib in place if needed):
 *   cl /nologo /std:c++17 /O2 /EHsc /MT /utf-8 /W4 /DMAPCONTRIB_SELFCHECK /Iinclude /Ithird_party\vicehook\inc ^
 *      tools\url_selfcheck.cpp /Fe:build\url_selfcheck.exe /link /NOLOGO /LIBPATH:third_party\vicehook\lib ViceHook.lib
 * or run tools\selfcheck.bat. */
#define MAPCONTRIB_SELFCHECK 1
#include "../src/MapContrib_Addon.cpp"

int main()
{
    float player[3] = {1234.56f, -789.12f, 12.345f};
    printf("missing-location:\n%s\n\n", build_missing_url(player).c_str());

    Marker shop;
    shop.x = 1220.0f;
    shop.y = -800.0f;
    shop.kind = "shop";
    shop.name = "Clothes shop & Caf\xC3\xA9";
    shop.type = "Clothes shop";
    shop.id = "clothing-001";
    double dx = shop.x - player[0];
    double dy = shop.y - player[1];
    double dist = sqrt(dx * dx + dy * dy);
    printf("wrong-location (nearest marker %.2f m away):\n%s\n\n", dist, build_wrong_url(shop, player, dist).c_str());

    Marker plain;
    plain.x = 1220.0f;
    plain.y = -800.0f;
    plain.kind = "weapon";
    plain.name = "Gun store";
    plain.type = "Weapon shop";
    plain.id = "gun-007";
    printf("wrong-location (plain name, %.2f m away):\n%s\n", dist, build_wrong_url(plain, player, dist).c_str());

    printf("\nencoding edge cases: '%s'\n", url_encode("a b&c=d/31.5+\xC3\xA9~-._").c_str());
    return 0;
}
