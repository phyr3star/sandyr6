# The SandyR6 Programming Cornerstone: From Basic Arrays to Pointers, Memory, Vectors & Full-System Architecture

> **Your exact starting line for this document:**
> You already understand **variables** (`int`, `float`), **math & `if`/`else`**, **`for`/`while` loops**, **basic functions**, and **fixed-size arrays** (`float a[10];`).
> You **do not** need to know pointers (`*`, `&`), dynamic memory (`malloc`/`free`), `std::vector`, structs, binary bits/hex, multi-file headers, threads, GUI event loops, or GPUs yet.
>
> Every single one of those concepts is built right here, **step by step, directly on top of basic arrays**, with zero skipped steps and zero jargon hand-waving. Read this document **before** [LEARNING_FROM_C_TO_SANDYR6.md](LEARNING_FROM_C_TO_SANDYR6.md), [TECHNICAL_GUIDE.md](TECHNICAL_GUIDE.md), and [AVX2_ISA_GPU_ROADMAP.md](AVX2_ISA_GPU_ROADMAP.md).

---

## Chapter 0 — Clearing Up the #1 Trap First: The Three Meanings of "Vector"

If you open a 3D C++ program like SandyR6, you will see the word **"vector"** everywhere—and it seems impossibly confusing until someone tells you a secret: **programmers accidentally reused the exact same English word for THREE completely unrelated things!**

Whenever you see "vector" in SandyR6, immediately ask *which of the three* it is:

| What You See in Code | What It ACTUALLY Is | Analogy to Basic Arrays |
|---|---|---|
| **`std::vector<float>`** or **`AlignedVector<float>`** | **1. A Resizable 1D Array** living in RAM. Nothing geometric at all! (The creator of C++'s standard library admits naming a dynamic array `vector` was a historical mistake.) | Like `float arr[N]`, except `N` can grow or shrink while the program runs! |
| **`Vec3`** (`{ float x, y, z; }`) | **2. A 3D Point or Arrow in Space** (3 floats bundled together: X mm, Y mm, Z mm). | Like a tiny 3-element array `float pt[3]`, but with named slots `.x`, `.y`, `.z`. |
| **`__m256`** (AVX / AVX2) | **3. An 8-Slot CPU Calculator Register** inside the silicon chip that does math on 8 `float`s at the exact same instant. | Takes 8 adjacent elements `arr[i .. i+7]` from an array and adds/multiplies all 8 in one tick! |

Hold onto that table. Just knowing those three definitions removes half the intimidation of reading SandyR6!

---

## Chapter 1 — What RAM Actually Looks Like (From `float a[4]` to Memory Addresses)

To understand pointers and memory management without memorizing weird rules, picture what your ZenBook's **8 GB of DDR4 RAM** physically looks like to the CPU.

RAM is **one giant street of numbered 1-byte mailboxes**, starting at mailbox `0` and counting up to mailbox `~8,589,934,591`:
- Each **1-byte mailbox** holds 8 binary bits (a number from `0` to `255`).
- Every mailbox has a unique **address** (its street number). Programmers write addresses in base-16 (**hexadecimal**, prefixed with `0x`, using digits `0-9` and `A-F`) simply because computer sizes are powers of 2.
- Small types take 1 mailbox; larger types take **4 or 8 consecutive mailboxes**:
  - `char` / `uint8_t` = **1 byte** (1 mailbox)
  - `int` / `uint32_t` / `float` = **4 bytes** (4 consecutive mailboxes)
  - `double` / `uint64_t` / **a memory address on 64-bit Linux** = **8 bytes** (8 consecutive mailboxes)

Now look at what happens in RAM when you write a basic array you already know:
```c
float a[4] = { 10.0f, 20.0f, 30.0f, 40.0f };
```

Suppose the computer places `a` starting at mailbox `0x1000`. Because each `float` takes **4 bytes**, RAM looks like this:

```text
Address:   0x1000      0x1004      0x1008      0x100C
         +-----------+-----------+-----------+-----------+
Value:   |   10.0f   |   20.0f   |   30.0f   |   40.0f   |
         +-----------+-----------+-----------+-----------+
Array:       a[0]        a[1]        a[2]        a[3]
```

Look closely at the pattern of addresses:
- `a[0]` lives at `0x1000 + 0 * 4` = `0x1000`
- `a[1]` lives at `0x1000 + 1 * 4` = `0x1004`
- `a[2]` lives at `0x1000 + 2 * 4` = `0x1008`
- `a[3]` lives at `0x1000 + 3 * 4` = `0x100C` (in hex, `8 + 4 = 12`, written `C`)

**That formula (`start_address + index * sizeof(element)`) is WHY C arrays start at index `0`!** Index `i` literally means *"how many elements to step forward from the starting mailbox."*

---

## Chapter 2 — Pointers Demystified Forever (`&`, `*`, `const`, `nullptr`)

Beginners fail at pointers because tutorials make them sound mysterious. Here is the entire truth:

> **A pointer is just a normal variable whose value is a mailbox number (a memory address).**
> On 64-bit Linux, *every* pointer (`int*`, `float*`, `char*`, `Mesh*`) is an **8-byte number** holding a street address like `0x1000`.
> The type (`float*` vs `int*`) simply tells the compiler: *"When you go visit that mailbox, read 4 bytes and interpret them as a `float` (not an `int`)."*

### 2.1 The Two Pointer Operators: `&` ("Where is it?") and `*` ("Go there!")

Suppose we have a normal `float`:
```c
float thickness = 2.5f;   // Lives at mailbox 0x2000, holds 2.5f
```

1. **The Address-Of Operator `&` ("Give me the mailbox number"):**
   - `&thickness` evaluates to `0x2000`.
   - We store that address inside a pointer variable declared with `float*`:
     ```c
     float* p = &thickness;  // p now holds the address 0x2000
     ```
2. **The Dereference Operator `*` ("Open the mailbox at this address"):**
   - Reading `*p` goes to mailbox `0x2000` and reads `2.5f`.
   - Writing `*p = 4.0f;` goes to mailbox `0x2000` and overwrites it—so **`thickness` itself is now `4.0f`!**

```text
   Variable `thickness` @ 0x2000          Pointer `p` @ 0x2050
  +-----------------------------+        +-----------------------------+
  |            2.5f             | <----- |           0x2000            |
  +-----------------------------+        +-----------------------------+
   *p reads/writes THIS box!              p holds the NUMBER 0x2000
```

*Confusing C grammar quirk to memorize once:*
- In a **declaration** (`float* p = ...;`), the `*` is part of the **type** ("`p` is a pointer-to-float").
- In an **expression** (`*p = 4.0f;`), the `*` is the **action** ("follow address `p` to its target mailbox").

### 2.2 Why Do Programs Need Pointers at All? (Three Reasons)

#### Reason 1: C Functions Pass Copies by Default!
If you write:
```c
void try_to_double(float x) {
    x = x * 2.0f;  // Only modifies a temporary local copy!
}
```
Calling `try_to_double(thickness)` leaves `thickness` unchanged! To let a function modify a caller's variable (or fill in an output result), pass **its address**:
```c
void double_in_place(float* x_ptr) {
    *x_ptr = (*x_ptr) * 2.0f;  // Follows the address back to caller's mailbox!
}
// Caller:
double_in_place(&thickness);   // Now `thickness` becomes 5.0f!
```
Look at `Mat4::inverted(bool* ok = nullptr)` in `src/core/avx_math.hpp`! It returns the inverted matrix, and if the caller passes `&was_ok`, it writes `*ok = true` or `*ok = false` to report whether the matrix was invertible!

#### Reason 2: Arrays Turn Into Pointers When Passed to Functions!
Suppose you have `float vx[100000];` (400,000 bytes!). If C copied all 400,000 bytes every time you called `compute_bounds(vx)`, your program would crawl to a halt.
Instead, in C, **passing an array to a function only passes the 8-byte starting address of element `0` (`&vx[0]`) — plus the element count!**

```c
// Inside this function, `arr` holds ONLY the starting address (e.g. 0x1000),
// so you MUST also pass `count` so the loop knows where to stop!
float sum_floats(const float* arr, size_t count) {
    float total = 0.0f;
    for (size_t i = 0; i < count; ++i) {
        total += arr[i];   // <-- Works identically to a basic array!
    }
    return total;
}
```
**Mind-blowing fact:** In C, `arr[i]` works on *any* pointer! In fact, the C compiler literally translates `arr[i]` into `*(arr + i)`:
- `arr + i` does **pointer arithmetic**: it automatically steps forward by `i * sizeof(float)` bytes (`0x1000 + i * 4`).
- `*(arr + i)` opens that mailbox!
- That means inside SandyR6's SIMD kernels (`avx_transform_points(float* x, float* y, float* z, size_t count, ...)`), `x`, `y`, and `z` are just the starting addresses of three `float` arrays, and `x + i` is the address of element `x[i]`!

#### Reason 3: Growing Memory Dynamically at Runtime (Chapter 4!)
Basic arrays (`float a[100]`) have a fixed size baked in when you compile. Pointers let you ask the OS for an array of *any* size (`12` triangles or `5,000,000` triangles) when the user opens an `.stl` file!

### 2.3 `const float*` vs. `float*` (Input Arrays vs. Output Arrays)
Look at any kernel in `src/core/avx_math.hpp`:
```cpp
void avx_transform_points_copy(
    const float* sx, const float* sy, const float* sz,   // <-- READ-ONLY inputs
    float* dx, float* dy, float* dz,                     // <-- WRITABLE outputs
    std::size_t count, const Mat4& mat);
```
- **`const float* sx`** means: *"I promise I will only READ `sx[i]`. If I accidentally write `sx[i] = 0`, the compiler will refuse to compile!"*
- **`float* dx`** (no `const`) means: *"This is an output buffer—I am going to WRITE new numbers into `dx[0 .. count-1]`."*
Just checking which pointers have `const` tells you instantaneously what a function reads vs. what it modifies!

### 2.4 `nullptr` (The "Pointing Nowhere" Safety Marker)
What if an output array is optional? Look at `avx_compute_face_normals_and_metrics(..., float* out_nx, float* out_ny, float* out_nz)`:
- Sometimes a caller wants surface area and volume, *without* storing normal vectors.
- Passing `nullptr` (address `0x0`, C's `NULL`) means *"no array provided."*
- Inside the function, you **always check** `if (out_nx != nullptr)` (or shorthand `if (out_nx)`) before writing `out_nx[t] = ...`!
- **Golden Rule:** Never dereference (`*p` or `p[i]`) a `nullptr`! Address `0x0` is locked by the Linux kernel so any accidental read/write triggers an instant `Segmentation fault` (`SIGSEGV`) instead of silently corrupting data.

---

## Chapter 3 — Bundling Variables Together: `struct`, `.`, `->`, and C++ References (`&`)

### 3.1 `struct` (Custom Data Bundles)
With basic variables, tracking 3 coordinates for 2 points takes 6 loose variables (`x1, y1, z1, x2, y2, z2`). A `struct` glues related fields into **one contiguous block of bytes**:

```c
struct Vec3 {
    float x;   // Offset +0 bytes (4 bytes)
    float y;   // Offset +4 bytes (4 bytes)
    float z;   // Offset +8 bytes (4 bytes)
};             // Total sizeof(Vec3) = 12 bytes!
```

- When you have a `Vec3` variable directly, use a **dot (`.`)**:
  ```c
  struct Vec3 pt = { 10.0f, 20.0f, 5.0f };
  pt.z = 8.0f;
  ```
- When you have a **pointer** to a `Vec3` (`Vec3* p = &pt;`), use an **arrow (`->`)**:
  ```c
  p->z = 8.0f;   // Exact shorthand for (*p).z = 8.0f !
  ```
  *(Whenever you see `viewport_->update()` or `obj->position` in SandyR6 UI code, `->` simply means "the variable on the left is a pointer to a struct/object; follow the address and grab that field.")*

### 3.2 C++ References (`const Mat4&` and `Mesh&`) — Pointers Wearing Clean Clothes!
In C, passing a big `struct` efficiently requires `*` and `&` everywhere (`transform(&mesh, &matrix)` and `matrix->m[0]`).
C++ added **References** (`T&`) purely for ergonomics and safety:

```cpp
// C style with pointers:
void scale_mesh_c(Mesh* m, const Vec3* factor);     // Caller writes: scale_mesh_c(&my_mesh, &f);

// C++ style with references (identically fast machine code!):
void scale_mesh_cpp(Mesh& m, const Vec3& factor);   // Caller writes: scale_mesh_cpp(my_mesh, f);
```
- Under the hood, the CPU still passes the **exact same 8-byte memory address**!
- The only differences are:
  1. A reference **cannot be `nullptr`** (it must always refer to a real existing variable).
  2. You use clean dot syntax (`m.vx`, `factor.x`) instead of `->`.
- **Rule of thumb when reading SandyR6:**
  - `const Mesh& m` = *"fast read-only access to caller's `Mesh` (zero copying!)"*
  - `Mesh& out_mesh` (no `const`) = *"this function will modify/fill caller's `Mesh` in place!"*

---

## Chapter 4 — Stack vs. Heap & Memory Management (Why Programs Need It)

Now you are ready for the biggest leap from toy scripts to real software: **Where do variables actually live in RAM, when are they born, and when do they die?**

Every running C/C++ program divides its RAM into two main working zones: **The Stack** and **The Heap**.

```text
+-------------------------------------------------------------------+
| THE STACK (~8 MB total on Linux — tiny, ultra-fast scratchpad)    |
|  - Local variables inside functions: `int i; float tmp[8]; Mat4 m;`|
|  - Grows downward automatically when you enter a function,        |
|    and vanishes INSTANTLY when the function hits `}`!             |
+-------------------------------------------------------------------+
                                  |
                                  v
                         (free address space)
                                  ^
                                  |
+-------------------------------------------------------------------+
| THE HEAP (Gigabytes of your 8 GB DDR4 RAM — huge, long-lived!)    |
|  - Large or dynamic data: 500,000 STL triangles, undo snapshots,  |
|    2560x1620 Halot R6 slice images, Qt UI windows.                |
|  - Stays alive across function calls until explicitly freed!      |
+-------------------------------------------------------------------+
```

### 4.1 Two Reasons Basic Fixed Arrays on the Stack Aren't Enough
1. **Size isn't known until runtime:** When the user clicks *File → Open STL*, the file might have `12` triangles (a cube) or `1,500,000` triangles (a sculpted figurine). You cannot hardcode `float vx[???];` when compiling!
2. **Stack Overflow:** The entire Stack on Linux is only **8 Megabytes**. If you write `float pixels[2560 * 1620];` (`16.6 MB`!) as a local array inside a function, it immediately smashes past the 8 MB stack limit and crashes with `Segmentation fault`!

### 4.2 Raw C Heap Management (`malloc` and `free`)
In plain C, you rent a block of Heap memory from the OS using `malloc(bytes)`, which returns the starting address (a pointer), and you hand it back with `free(ptr)` when done:

```c
#include <stdlib.h>

void process_layer(size_t num_floats) {
    // 1. Rent `num_floats * 4` bytes on the Heap:
    float* buf = (float*)malloc(num_floats * sizeof(float));
    if (buf == NULL) {
        return; // Out of RAM! Always check!
    }

    // 2. Use `buf` EXACTLY like a basic array!
    for (size_t i = 0; i < num_floats; ++i) {
        buf[i] = 0.0f;
    }

    // 3. Return the memory to the Heap before `buf` goes out of scope!
    free(buf);
}
```
*(In SandyR6's `src/core/avx_math.hpp`, look at `AlignedAllocator::allocate`: it uses `posix_memalign(&ptr, 64, bytes)` instead of plain `malloc(bytes)`—which does the exact same heap allocation, with one extra guarantee: the starting address is divisible by `64` so 64-byte DDR4 cache lines and 32-byte AVX2 loads line up perfectly!)*

### 4.3 The Four Classic Heap Bugs (Why Manual `free()` Is Hard in Large Apps)
1. **Memory Leak:** A function returns early on an error (`if (bad_file) return;`) *before* reaching `free(buf)`. Those megabytes stay rented forever until your laptop runs out of RAM!
2. **Use-After-Free (Dangling Pointer):** Calling `free(buf)` and then accidentally reading `buf[0]` afterward—that mailbox may now belong to another object!
3. **Double Free:** Calling `free(buf)` twice on the same address—corrupts the heap manager and crashes.
4. **Buffer Overflow:** Allocating `100` floats and writing `buf[100] = 1.0f` (valid indices are `0..99`!).

---

## Chapter 5 — How `std::vector` Solves Memory Management Forever

Once you see how `malloc` and `free` work—and how easy it is to forget `free` on an early `return`—C++'s `std::vector<float>` (and SandyR6's 64-byte-aligned `AlignedVector<float>`) becomes **100% transparent**.

### 5.1 What a `std::vector<float>` Really Is Inside (Just 3 Variables!)
A `std::vector<float>` is literally a 24-byte `struct` on the Stack managing a Heap array for you:

```text
Stack variable `AlignedVector<float> vx`:            Heap block (64-byte aligned in DDR4 RAM):
+------------------+                                +-------+-------+-------+-------+-------+-------+
| data     (ptr)   | -----------------------------> |  1.0  |  2.5  | -3.0  |  4.0  | (unused cap)  |
| size     = 4     |  (how many valid floats now)   +-------+-------+-------+-------+-------+-------+
| capacity = 6     |  (total slots rented so far)     vx[0]   vx[1]   vx[2]   vx[3]
+------------------+
```

- **When `vx` is created:** `data = nullptr, size = 0, capacity = 0`.
- **When you call `vx.push_back(9.0f)`:**
  - If `size < capacity`, it simply writes `data[size] = 9.0f; size++;` (instant!).
  - If `size == capacity`, it rents a **2x bigger** Heap array, copies the old floats over, `free`s the old array, and updates `data` and `capacity`!
- **When `vx` reaches the closing `}` of its function or `Mesh` is deleted (RAII):**
  - C++ **automatically** calls `vx`'s destructor, which calls `free(data)`—even if you returned early from an `if` statement! **Zero memory leaks, zero manual `free()` calls!**

### 5.2 The Only 7 Vector Methods You Need in SandyR6

| What You Write | What It Means in Plain Array Terms |
|---|---|
| `AlignedVector<float> vx;` | Create an empty resizable float array (starts at size 0). |
| `vx.resize(1000);` | Make the array hold `1000` floats (`vx[0]` through `vx[999]`), ready to read/write. |
| `vx.reserve(1000);` | Pre-rent space for `1000` floats up front (`size` stays `0`) so `push_back` won't re-copy repeatedly. |
| `vx.push_back(3.5f);` | Append `3.5f` to the end (`size` increases by 1). |
| `vx.size()` | Returns how many elements are currently in the array (`size_t`). |
| `vx[i]` | Read or write element `i` (just like a basic C array `arr[i]`!). |
| **`vx.data()`** | **Hands you the raw C pointer (`float*`) to element `0`!** Used everywhere in SandyR6 to pass `vx.data()` into fast C/SIMD/GPU functions! |

> **One Crucial Vector Trap to Remember:**
> Never save a pointer `float* p = &vx[0];` and then call `vx.push_back(...)`! Why? Because if `push_back` runs out of `capacity`, it allocates a *brand-new* Heap block and `free`s the old one—leaving `p` pointing at freed memory! Either `reserve()` first, or store **integer indices** (`uint32_t idx = 0;`) instead of pointers! (That's also why SandyR6's `Mesh` uses integer indices `i0, i1, i2` rather than pointers!)

### 5.3 What About `std::move(mesh)`? (Transferring Ownership in 3 Nanoseconds)
Sometimes you see `scene_.add_object("Box", std::move(base), false);` in SandyR6.
- Normally, `Mesh b = a;` **copies** every single Heap array (allocating megabytes and copying every vertex).
- `Mesh b = std::move(a);` simply **steals the 24-byte `{ data, size, capacity }` pointers** from `a` and sets `a`'s pointers to `nullptr`! Zero heap allocation, zero copying—even for a 2,000,000-triangle mesh!

---

## Chapter 6 — How SandyR6 Builds Entire 3D Worlds & 2D Resin Slices Out of Plain 1D Arrays

Here is the best news in this entire document: **Because you already understand 1D arrays (`arr[i]`), you already understand the core data structures of SandyR6!**

### 6.1 A 3D `Mesh` Is Literally Just Six 1D Arrays!
Open `src/core/mesh.hpp` and look inside `struct Mesh`. Strip away the helper functions and all you see are **six resizable 1D arrays**:

```cpp
// 1. Vertex coordinates (3 parallel float arrays of length V = vertex_count):
AlignedVector<float> vx;   // X coordinate (in millimeters) of vertex 0, 1, ..., V-1
AlignedVector<float> vy;   // Y coordinate (in millimeters) of vertex 0, 1, ..., V-1
AlignedVector<float> vz;   // Z coordinate (in millimeters) of vertex 0, 1, ..., V-1

// 2. Triangle corners (3 parallel integer arrays of length T = triangle_count):
AlignedVector<uint32_t> i0; // Index of corner 0 for triangle 0, 1, ..., T-1
AlignedVector<uint32_t> i1; // Index of corner 1 for triangle 0, 1, ..., T-1
AlignedVector<uint32_t> i2; // Index of corner 2 for triangle 0, 1, ..., T-1
```

Let's trace a flat $10\text{ mm} \times 10\text{ mm}$ square on the build plate ($Z = 0$) made of **4 vertices** and **2 triangles**:

```text
   Vertex 3 (0,10,0) -------- Vertex 2 (10,10,0)
          |               /        |
          |   Tri 1     /          |
          |           /    Tri 0   |
          |         /              |
   Vertex 0 (0,0,0) --------- Vertex 1 (10,0,0)

Vertex Arrays (length 4):                Triangle Index Arrays (length 2):
  Index v :    0     1      2     3        Index t :   0    1
  vx[v]   : [ 0.0, 10.0, 10.0,  0.0 ]      i0[t]   : [ 0,   0 ]
  vy[v]   : [ 0.0,  0.0, 10.0, 10.0 ]      i1[t]   : [ 1,   2 ]
  vz[v]   : [ 0.0,  0.0,  0.0,  0.0 ]      i2[t]   : [ 2,   3 ]
```

Look how you look up the 3 corners of **Triangle `t`** in C:
- Corner 0 is at vertex index `uint32_t p0 = i0[t];` → coordinates `(vx[p0], vy[p0], vz[p0])`!
- Corner 1 is at vertex index `uint32_t p1 = i1[t];` → coordinates `(vx[p1], vy[p1], vz[p1])`!
- Corner 2 is at vertex index `uint32_t p2 = i2[t];` → coordinates `(vx[p2], vy[p2], vz[p2])`!

**Why store indices (`i0, i1, i2`) instead of repeating coordinates for every triangle?**
1. **Saves ~2x RAM:** In a closed 3D mesh, each vertex is shared by ~6 neighboring triangles! Storing each vertex once and indexing it with `uint32_t` saves megabytes of DDR4 bandwidth.
2. **Moving one vertex moves every connected triangle cleanly** without ripping seams open!
3. **Why separate `vx[], vy[], vz[]` (Structure-of-Arrays) instead of `Vec3 verts[]`?** Because AVX / AVX2 loads 8 consecutive `float`s (`vx[0..7]`, `vy[0..7]`, `vz[0..7]`) straight into three 256-bit CPU registers in 3 instructions!

### 6.2 A 2D LCD Resin Slice (`1620 × 2560`) Is ALSO Just One 1D Array!
The Creality Halot R6 has a `1620`-pixel-wide by `2560`-pixel-tall UV LCD screen (`4,147,200` pixels per layer).
Instead of messy array-of-pointers 2D allocations, systems programmers **always flatten 2D grids into a single 1D array** of size `width * height`:

```cpp
std::vector<uint8_t> image(1620 * 2560, 0); // 4,147,200 bytes, all initialized to 0 (black/off)

// To access pixel at column `x` (0..1619) and row `y` (0..2559):
size_t idx = static_cast<size_t>(y) * 1620 + static_cast<size_t>(x);
image[idx] = 127; // Turn UV pixel ON (max 7-bit brightness on Halot R6)
```
Why? Because row `y` is stored right next to row `y + 1` in one unbroken block of DDR4 RAM—zero extra pointers, zero heap fragmentation, and blazing-fast scanline fills!

---

## Chapter 7 — Bits, Bytes, Hexadecimal, Masks & Binary Files

Because SandyR6 writes binary `.stl` meshes, compressed `.sr6` project files, `.cxdlpv4` printer slices, and SIMD masks, you will frequently see fixed-width integers and bitwise operators. Here is everything you need to read them fluently.

### 7.1 Fixed-Width Integer Types (`#include <cstdint>`)
Plain C `int` or `long` can change size on different platforms. Fixed-width types state their exact bit size in their name:
- `uint8_t` = **u**nsigned **8**-bit integer (`1` byte: `0` to `255`). Used for raw file bytes and grayscale pixels.
- `uint16_t` = **u**nsigned **16**-bit integer (`2` bytes: `0` to `65,535`). Used for RGB565 preview thumbnails.
- `uint32_t` = **u**nsigned **32**-bit integer (`4` bytes: `0` to `~4.29 billion`). Used for triangle vertex indices and CRC-32 checksums.
- `uint64_t` / `std::size_t` = **u**nsigned **64**-bit integer (`8` bytes). **`size_t` is the standard type for array lengths, loop counters `i`, and byte counts.**

### 7.2 Bitwise Operators (Operating on the 8 Light Switches Inside a Byte)
Every integer is stored in binary (powers of 2: `... 128, 64, 32, 16, 8, 4, 2, 1`).
- `a & b` (**AND**): bit is `1` only where **both** `a` and `b` have `1` (used to test or clear bits).
- `a | b` (**OR**): bit is `1` where **either** `a` or `b` has `1` (used to combine option flags, like `VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT`).
- `a ^ b` (**XOR**): bit is `1` where `a` and `b` **differ** (used in CRC-32 checksums).
- `~a` (**NOT**): flips every `0` to `1` and `1` to `0`.
- `a << k` (**Left Shift**): shifts bits left by `k` slots (multiplies by $2^k$). Example: `1u << 5` puts a `1` in bit position 5 (`32`), used in `CPUID` to test whether bit 5 (AVX2!) is turned on!
- `a >> k` (**Right Shift**): shifts bits right by `k` slots (divides unsigned integers by $2^k$).

**Decode This Real Line From SandyR6's SIMD Kernels!**
In every AVX/AVX2 kernel, you will see:
```cpp
const std::size_t simd_end = count & ~std::size_t(7);
```
What does that do?
- `7` in binary ends with `...00000111` (the remainder bits `0..7`).
- `~size_t(7)` flips all bits to `...11111000`.
- `count & ~size_t(7)` zeroes out the bottom 3 bits—**rounding `count` DOWN to the nearest multiple of 8!**
  - If `count == 103`: `simd_end` becomes `96` (`12` batches of 8 floats for AVX/AVX2!), and the regular scalar tail loop handles elements `96, 97, 98, 99, 100, 101, 102`!

### 7.3 Text Files vs. Binary Files (And Endianness)
- **Text file (`.obj`):** Stores numbers as human-readable ASCII characters (`"12.500"` = 6 character bytes `'1','2','.','5','0','0'`) that must be parsed digit-by-digit back into a `float`. Easy to read in a text editor, slow and bulky on disk.
- **Binary file (`.stl`, `.cxdlpv4`):** Dumps the raw 4-byte IEEE-754 `float` or `uint32_t` mailboxes directly from RAM onto disk! Compact and 20x faster to load.
- **Endianness (Byte Order):** When writing a 4-byte `uint32_t` like `0x12345678` to disk:
  - **Little-Endian** (Intel x86-64, ARM64 Android, and `.stl` files): writes least-significant byte first (`78 56 34 12`).
  - **Big-Endian** (Network headers and Creality `.cxdlpv4` headers/CRC-32!): writes most-significant byte first (`12 34 56 78`), which is why `.cxdlpv4` code shifts bytes explicitly: `(b0 << 24) | (b1 << 16) | (b2 << 8) | b3`.

---

## Chapter 8 — How Multi-File Projects Work (`.hpp`, `.cpp`, Compiler, Linker & CMake)

When you only write 100-line C programs, everything fits in one `main.c`. Why does SandyR6 have dozens of `.hpp` and `.cpp` files?

1. **Header Files (`.hpp` / `.h`) = The Restaurant Menu (Declarations Only):**
   - Lists *what types and functions exist* (`struct Mesh { ... };`, `Mesh make_box(float w, float d, float h);`) without the heavy code inside them.
   - `#pragma once` at line 1 tells the preprocessor: *"Only paste this menu once per `.cpp` file, even if multiple headers `#include` it."*
   - `#include "core/mesh.hpp"` literally copy-pastes `mesh.hpp` at the top of a `.cpp` file so the compiler knows the exact argument types and struct sizes.
2. **Source Files (`.cpp` / `.c`) = The Kitchens (Definitions / Actual Machine Code):**
   - Each `.cpp` file is compiled **completely independently** into its own `.o` machine-code file!
   - If you only edit `src/core/isa/avx2_xform.cpp`, Ninja (`cmake --build build`) only recompiles **that one 5 KB file** (0.2 seconds!) instead of recompiling all 6,300 lines of `main_window.cpp`!
   - **Critical architectural superpower:** Because each `.cpp` file is compiled separately, CMake (`cmake/SandyR6Isa.cmake`) can compile `scalar_geom.cpp` with `-mno-avx`, `avx1_geom.cpp` with `-mavx -mno-avx2`, and `avx2_xform.cpp` with `-mavx2 -mfma`—and link all three `.o` files peacefully into one executable!
3. **Namespaces (`namespace sandyr6 { ... }`):**
   - Prevents name collisions with Qt or Linux system headers (so `sandyr6::Ray` can never clash with a third-party `Ray`), equivalent to prefixing C functions with `sandyr6_`.

---

## Chapter 9 — Functions as Data: Function Pointers & Runtime Dispatch

In machine hardware, **functions live at memory addresses in RAM too** (inside the read-only code segment)! That means you can store *"which function to call"* inside a pointer variable, just like storing *"which array to read."*

Watch how simple this is in plain C:
```c
// Two functions with the EXACT same parameter types and return type:
float calc_slow_scalar(const float* a, size_t n) { /* plain loop */ }
float calc_fast_avx2  (const float* a, size_t n) { /* AVX2 loop  */ }

int main(void) {
    // Declare a function pointer `chosen_fn` matching `(const float*, size_t) -> float`:
    float (*chosen_fn)(const float*, size_t) = &calc_slow_scalar;

    if (cpu_supports_avx2()) {
        chosen_fn = &calc_fast_avx2;   // Point to the fast version instead!
    }

    float data[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    float ans = chosen_fn(data, 8);    // Calls whichever function was chosen at startup!
}
```
Now bundle 11 of those function pointers into one `struct IsaKernelTable` (one pointer per math kernel), create three static tables (`kScalarTable`, `kAvx1Table`, `kAvx2Table`), and pick the best supported table once when SandyR6 starts up. **That is the entire secret of multi-ISA runtime dispatch**—no magic, just a `struct` holding function addresses!

---

## Chapter 10 — The Three Execution Worlds in SandyR6: Threads, GUI Event Loops & GPUs

Up to now, your C programs ran **one line at a time, top-to-bottom in `main()`, and exited**. SandyR6 uses three broader execution models—and all three are easy once someone draws the picture:

### 10.1 Multithreading (OpenMP, Data Races, Atomics & Mutexes)
Your i5-7200U has **2 physical cores / 4 hardware threads**. If you transform 200,000 triangles on 1 thread, 75% of your CPU sits idle!
- **OpenMP Parallel Loops (`#pragma omp parallel for`):**
  Adding one pragma line above an array `for` loop tells the compiler to split `0 .. 199,999` into 4 non-overlapping slices:
  - Thread 0 processes `dx[0 .. 49999]`
  - Thread 1 processes `dx[50000 .. 99999]`
  - Thread 2 processes `dx[100000 .. 149999]`
  - Thread 3 processes `dx[150000 .. 199999]`
  Because no two threads write to the same `dx[i]` mailbox, **zero collisions happen** and it runs up to ~2.5–3.5x faster!
- **What Is a Data Race? (The #1 Threading Bug):**
  What if all 4 threads write `total_area += tri_area;` into the *same* `total_area` mailbox simultaneously? Thread 0 and Thread 1 both read `100.0`, add `5.0`, and both write `105.0`—losing `5.0`!
  - *Fix 1 (Loop sums):* `#pragma omp parallel for reduction(+:total_area)` gives each thread its own private partial sum and adds the 4 totals safely at the end!
  - *Fix 2 (Single shared counter/flag):* `std::atomic<uint64_t>` uses special hardware instructions so two threads never clobber a counter (used in `MemoryBudget` and `active_isa_level()`).
  - *Fix 3 (Multi-step critical section):* `std::mutex mtx;` + `std::lock_guard<std::mutex> lock(mtx);` acts like a bathroom key—only one thread can hold the lock at a time; others wait politely until `lock` leaves `{ ... }`.

### 10.2 Event-Driven GUI Programming (How Qt 6 Actually Runs)
In `src/main.cpp`, `return app.exec();` enters an infinite **Event Loop**:
1. The app sleeps (using **0% CPU**!) waiting for OS events (mouse move, key press, button click, window resize, WiFi packet).
2. When you click *"Slice to Halot R6"*, Qt invokes the connected C++ function ("Slot") you wired to that button's `clicked` signal.
3. When you orbit the 3D camera, `viewport_->update()` asks Qt to call `ViewportWidget::paintGL()` on the next 60 Hz monitor frame to redraw the triangles.
- **Two Golden GUI Rules:**
  1. Never run a 3-second calculation directly on the main UI thread without progress updates (the window freezes); run long jobs on a worker thread.
  2. Background threads must **never** touch Qt UI widgets (`QLabel*`, `QProgressBar*`) directly—widgets are not thread-safe! Post results back to the main UI thread instead.

### 10.3 GPU Programming (OpenGL Rendering vs. Vulkan Compute)
Your laptop has **two completely separate computers** inside it connected by a PCIe cable:
1. **Host (CPU + 8 GB DDR4 RAM):** Fewer cores (4 threads), super smart at complex branching (`if/else`, file I/O, menus, BSP trees).
2. **Device (NVIDIA GeForce 940MX + 2 GB DDR3 VRAM):** Hundreds of tiny math cores (384 CUDA/shader cores), **separate physical RAM (VRAM)**!

How does a **Vulkan Compute Shader** (`.comp`) work compared to a C `for` loop?
Look side by side:

```c
// On CPU (1 thread loops over `i` from 0 to count-1):
void offset_cpu(float* px, const float* nx, uint32_t count, float dist) {
    for (uint32_t i = 0; i < count; ++i) {
        px[i] += nx[i] * dist;
    }
}
```
```glsl
// On GPU (GLSL .comp shader — NO `for` loop! The GPU launches `count` parallel workers,
// and each worker asks "what is MY index `i`?"):
void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i >= pc.count) return;
    px[i] += nx[i] * pc.distance;
}
```
**That's it!** A GPU compute shader is literally the **inside body of a C array `for` loop**, executed simultaneously across thousands of hardware threads—after your C++ host code copies the input arrays (`px`, `nx`) into GPU-accessible buffers and waits on a `VkFence` for the GPU to finish!

---

## Chapter 11 — 8 Bite-Sized Weekend Exercises (Build Muscle Memory Before Touching SandyR6)

Create a scratch folder `mkdir -p ~/cornerstone_drills && cd ~/cornerstone_drills` and type (don't copy-paste!) each 20-line program below, compiling every one with sanitizers turned on:
```bash
gcc -Wall -Wextra -g -fsanitize=address,undefined drill1.c -o drill1 && ./drill1
```

1. **Drill 1 — Watch Array Mailboxes in RAM (`drill1.c`):**
   Declare `float a[4] = {10, 20, 30, 40};` and loop `i = 0..3`, printing `printf("i=%zu val=%.1f addr=%p\n", i, a[i], (void*)&a[i]);`. Confirm each address steps up by **4**!
2. **Drill 2 — Mutate Through a Pointer (`drill2.c`):**
   Write `void clamp_to_plate(float* z_mm)` that sets `*z_mm = 0.0f` if `*z_mm < 0.0f`. Test it by passing `&part_z` from `main()` and printing `part_z` before and after.
3. **Drill 3 — Read-Only vs. Writable Array Pointers (`drill3.c`):**
   Write `void scale_copy(const float* src, float* dst, size_t n, float scale)`. Pass an input array and an output array of 6 floats. Try temporarily writing `src[0] = 1.0f;` inside the function and read the exact compiler error GCC gives you for violating `const`!
4. **Drill 4 — `struct Vec3` & Pointer Arrow `->` (`drill4.c`):**
   Define `struct Vec3 { float x, y, z; };`. Write `void translate_vec(struct Vec3* v, float dx, float dy, float dz)` using `v->x += dx;`. Print `sizeof(struct Vec3)` (verify it is `12`).
5. **Drill 5 — Heap Allocation & Catching a Bug With ASan (`drill5.c`):**
   Allocate `size_t n = 100000;` floats with `malloc(n * sizeof(float))`, fill them, sum them, and `free()` them. Then **intentionally** read `buf[n]` (1 element past the end!) or comment out `free(buf)` and run `./drill5`—watch AddressSanitizer catch your bug red-handed with the exact line number! Fix it so `./drill5` exits cleanly.
6. **Drill 6 — Build Your Own 30-Line `FloatVec` (`drill6.c`):**
   Create `struct FloatVec { float* data; size_t size; size_t capacity; };` with `vec_init`, `vec_push(&v, val)` (calling `realloc` to double `capacity` whenever `size == capacity`), and `vec_free(&v)`. Push 1,000 numbers and verify `v.size == 1000` with zero ASan leaks. Congratulations—you just built `std::vector` from scratch!
7. **Drill 7 — Miniature 6-Array `Mesh` (`drill7.c`):**
   Store the 8 corners of a $20 \times 20 \times 20\text{ mm}$ cube in `vx[8], vy[8], vz[8]` and its 12 triangles in `i0[12], i1[12], i2[12]`. Loop `t = 0..11`, look up the 3 corners `p0 = i0[t], p1 = i1[t], p2 = i2[t]`, compute the signed tetrahedron volume `(1.0/6.0) * v0 . ((v1-v0) x (v2-v0))`, sum all 12, and watch your program print **`8000.0 mm^3` (`8.0 mL`)**!
8. **Drill 8 — Function-Pointer Table (`drill8.c`):**
   Put two functions (`add_tax_a`, `add_tax_b`) inside `struct Ops { float (*apply)(float); };`, pick one based on `argc`, and call `ops.apply(100.0f)`.

Once you finish Drills 1–8 (they take a single weekend afternoon!), move directly to **[LEARNING_FROM_C_TO_SANDYR6.md](LEARNING_FROM_C_TO_SANDYR6.md)** → **[TECHNICAL_GUIDE.md](TECHNICAL_GUIDE.md)** → **[AVX2_ISA_GPU_ROADMAP.md](AVX2_ISA_GPU_ROADMAP.md)**. Nothing in SandyR6 will ever look like black magic to you again.

---

## Chapter 12 — The SandyR6 Symbol Decoder Ring (Keep Open Next to Your Editor!)

| What You See in SandyR6 Code | Plain-English Translation |
|---|---|
| `float* dx` | Writable array/pointer: memory address of one or more `float`s we will write into. |
| `const float* sx` | Read-only array/pointer: memory address of `float`s we promise not to modify. |
| `&my_var` | *"Address-of `my_var`"* (when in an expression like `func(&my_var)`). |
| `const Mesh& m` | *"Pass `m` by read-only reference"* (fast 8-byte address under the hood, zero copy, `.` syntax, cannot be null). |
| `Mesh& out` | *"Pass `out` by writable reference"* (function modifies caller's `Mesh` directly). |
| `p->x` | Follow pointer `p` to its struct and access field `x` (same as `(*p).x`). |
| `AlignedVector<float>` | Resizable heap-allocated 1D `float` array whose starting address is divisible by 64 bytes (for DDR4 & AVX/AVX2). |
| `v.data()` | Give me the raw C starting address (`float*`) of resizable array `v`. |
| `std::move(mesh)` | Transfer ownership of `mesh`'s heap arrays in ~3 ns without copying a single vertex. |
| `nullptr` | Pointer holding `0x0` ("points nowhere / optional argument omitted"). Always check `if (p)` before `*p`! |
| `std::size_t` | Unsigned 64-bit integer used for array sizes, indices, and byte counts. |
| `uint8_t` / `uint32_t` / `uint64_t` | Unsigned exact-width integers of `1`, `4`, and `8` bytes. |
| `static_cast<float>(i)` | Explicit C++ type conversion (same as C's `(float)i`, checked safely by the compiler). |
| `reinterpret_cast<const __m256i*>(p)` | *"Treat raw memory address `p` as pointing to a 256-bit SIMD integer chunk without converting bits."* |
| `count & ~std::size_t(7)` | Round `count` down to the largest multiple of `8` (for 8-wide AVX/AVX2 loops). |
| `alignas(32)` / `alignas(64)` | Force the compiler to place this struct or stack array at an address divisible by 32 or 64. |
| `std::atomic<uint64_t>` | Thread-safe 64-bit variable readable/writable across CPU threads without data-race corruption. |
| `std::lock_guard<std::mutex> lk(m)` | Lock mutex `m` right now, and automatically unlock it when leaving the current `{ ... }` block. |
| `[&](int idx) { ... }` | Local inline helper function ("lambda") that can read/modify local variables in the surrounding function. |
| `__m256` / `__m256i` | One 256-bit AVX/AVX2 CPU register holding **8 `float`s** (`__m256`) or **8 `int32_t`s** (`__m256i`) side by side. |
