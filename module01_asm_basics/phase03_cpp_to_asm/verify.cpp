#include <gtest/gtest.h>
#include <cstddef>
#include <cmath>

// Implementations (self-contained)
int classify(int x) {
    if (x > 0) return 1;
    else if (x < 0) return -1;
    else return 0;
}
int sum_array(const int* arr, int n) {
    int s = 0;
    for (int i = 0; i < n; ++i) s += arr[i];
    return s;
}
const char* day_name(int d) {
    static const char* days[] = {"Sunday","Monday","Tuesday","Wednesday","Thursday","Friday","Saturday"};
    if (d < 0 || d > 6) return "Unknown";
    return days[d];
}
struct Point3D { float x, y, z; int id; };
float point_length_squared(const Point3D& p) { return p.x*p.x + p.y*p.y + p.z*p.z; }
struct Animal { virtual int sound() const { return 0; } virtual ~Animal() = default; int id; };
struct Dog : Animal { int sound() const override { return 1; } };
struct Cat : Animal { int sound() const override { return 2; } };
int make_sound(const Animal& a) { return a.sound(); }

TEST(CppToAsm, IfElse) {
    EXPECT_EQ(classify(5),  1);
    EXPECT_EQ(classify(-3), -1);
    EXPECT_EQ(classify(0),  0);
}

TEST(CppToAsm, ForLoop) {
    int arr[] = {1, 2, 3, 4, 5};
    EXPECT_EQ(sum_array(arr, 5), 15);
    EXPECT_EQ(sum_array(arr, 0), 0);
}

TEST(CppToAsm, SwitchJumpTable) {
    EXPECT_STREQ(day_name(0), "Sunday");
    EXPECT_STREQ(day_name(3), "Wednesday");
    EXPECT_STREQ(day_name(6), "Saturday");
    EXPECT_STREQ(day_name(7), "Unknown");
}

TEST(CppToAsm, StructLayout) {
    // Verify struct layout matches our expectations
    EXPECT_EQ(sizeof(Point3D), 16u);
    EXPECT_EQ(offsetof(Point3D, x),  0u);
    EXPECT_EQ(offsetof(Point3D, y),  4u);
    EXPECT_EQ(offsetof(Point3D, z),  8u);
    EXPECT_EQ(offsetof(Point3D, id), 12u);

    Point3D p = {3.0f, 4.0f, 0.0f, 1};
    EXPECT_FLOAT_EQ(point_length_squared(p), 25.0f);
}

TEST(CppToAsm, VirtualDispatch) {
    Dog dog; Cat cat;
    // Virtual call should dispatch to the correct override
    EXPECT_EQ(make_sound(dog), 1);
    EXPECT_EQ(make_sound(cat), 2);

    // vtable pointer is the first 8 bytes of the object
    // dog's vtable != cat's vtable
    const void* dog_vtable = *reinterpret_cast<const void* const*>(&dog);
    const void* cat_vtable = *reinterpret_cast<const void* const*>(&cat);
    EXPECT_NE(dog_vtable, cat_vtable);
}

TEST(CppToAsm, SizeofObjects) {
    // Animal has vtable ptr (8) + int id (4) + padding (4) = 16
    EXPECT_EQ(sizeof(Animal), 16u);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
