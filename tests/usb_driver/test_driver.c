// libusbhsfs'in FatFs katmanı (yamalı) gerçek bir exFAT görüntüsünde: okuma
// önbelleği yanlış veri döndürmemeli, klasör gezmek az sayıda USB komutu istemeli.
//   test_driver GÖRÜNTÜ          doğruluk + komut sayısı
//   test_driver GÖRÜNTÜ ölç N    N oyun klasörü kurar, tarama ve boş alanın komut sayısını yazar
#include "usbhsfs_scsi.h"
#include "fatfs/ff.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

static int image, failures, checks;
static u64 commands;

bool usbHsFsScsiReadLogicalUnitBlocks(UsbHsFsDriveLogicalUnitContext *lun, void *buf, u64 block, u32 count) {
    ++commands;
    const ssize_t size = (ssize_t)count * lun->block_length;
    return block + count <= lun->block_count && pread(image, buf, size, block * lun->block_length) == size;
}
bool usbHsFsScsiWriteLogicalUnitBlocks(UsbHsFsDriveLogicalUnitContext *lun, const void *buf, u64 block, u32 count) {
    const ssize_t size = (ssize_t)count * lun->block_length;
    return block + count <= lun->block_count && pwrite(image, buf, size, block * lun->block_length) == size;
}

static void check(bool ok, const char *what) {
    ++checks;
    if (!ok) {
        ++failures;
        fprintf(stderr, "HATA: %s\n", what);
    }
}

static FATFS *mount(UsbHsFsDriveLogicalUnitContext *lun, bool readOnly) {
    FATFS *fs = calloc(1, sizeof(FATFS));
    fs->ro_flag = readOnly;
    pread(image, fs->win, 512, 0);
    if (ff_mount(fs, lun) != FR_OK) {
        fprintf(stderr, "bağlanamadı\n");
        exit(1);
    }
    return fs;
}

// Tarayıcının yaptığı gibi: her klasör kökten başlayan yoluyla açılır.
static u32 walk(FATFS *fs, const char *path) {
    FFDIR dir;
    FILINFO info;
    u32 files = 0;
    if (ff_opendir(&dir, fs, path) != FR_OK) {
        check(false, path);
        return 0;
    }
    while (ff_readdir(&dir, &info) == FR_OK && info.fname[0]) {
        if (!strcmp(info.fname, ".") || !strcmp(info.fname, "..")) continue;
        char next[1200];
        snprintf(next, sizeof(next), "%s/%s", path, info.fname);
        files += (info.fattrib & AM_DIR) ? walk(fs, next) : 1;
    }
    ff_closedir(&dir);
    return files;
}

static void measure(UsbHsFsDriveLogicalUnitContext *lun, int games) {
    FATFS *fs = mount(lun, false);
    ff_mkdir(fs, "/Oyunlar");
    for (int i = 0; i < games; ++i) {
        char path[300];
        snprintf(path, sizeof(path), "/Oyunlar/Uzunca Bir Oyun Adi Numara %04d [0100%08d0000][v0]", i, i);
        ff_mkdir(fs, path);
        strcat(path, "/oyun.nsp");
        FFFIL file;
        check(ff_open(&file, fs, path, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK, path);
        ff_close(&file);
    }
    free(lun->read_cache);
    lun->read_cache = NULL;
    fs = mount(lun, true);
    commands = 0;
    const u32 files = walk(fs, "");
    printf("tarama: %u dosya, %llu USB komutu\n", files, (unsigned long long)commands);
    DWORD freeClusters = 0;
    commands = 0;
    check(ff_getfree(fs, &freeClusters) == FR_OK, "boş alan");
    printf("boş alan: %llu GB, %llu USB komutu\n", (unsigned long long)((u64)freeClusters * fs->csize * 512 / 1000000000), (unsigned long long)commands);
}

enum { kFiles = 24, kMaxSize = 90000 };
static u8 model[kFiles][kMaxSize];
static u32 sizes[kFiles];
static u8 buffer[kMaxSize];

static void compare(FATFS *fs, const char *when) {
    for (int i = 0; i < kFiles; ++i) {
        char path[64];
        snprintf(path, sizeof(path), "/k%d/dosya%d.bin", i % 5, i);
        FFFIL file;
        if (ff_open(&file, fs, path, FA_READ) != FR_OK) {
            check(sizes[i] == 0, when);
            continue;
        }
        u32 done = 0;
        UINT got = 0;
        while (done < sizeof(buffer) && ff_read(&file, buffer + done, 1 + rand() % 7000, &got) == FR_OK && got && done + 7000 < sizeof(buffer)) done += got;
        check(done == sizes[i] && !memcmp(buffer, model[i], sizes[i]), when);
        ff_close(&file);
    }
}

static void correctness(UsbHsFsDriveLogicalUnitContext *lun) {
    FATFS *fs = mount(lun, false);
    srand(7);
    for (int i = 0; i < 5; ++i) {
        char path[32];
        snprintf(path, sizeof(path), "/k%d", i);
        check(ff_mkdir(fs, path) == FR_OK, path);
    }
    for (int round = 0; round < 600; ++round) {
        const int i = rand() % kFiles;
        char path[64];
        snprintf(path, sizeof(path), "/k%d/dosya%d.bin", i % 5, i);
        if (rand() % 5 == 0 && sizes[i]) {
            check(ff_unlink(fs, path) == FR_OK, "silme");
            sizes[i] = 0;
        } else { // rastgele yere yaz; araya okuma girer ki önbellek dolu olsun
            const u32 at = sizes[i] ? rand() % sizes[i] : 0, size = 1 + rand() % 9000;
            if (at + size > kMaxSize - 8000) continue;
            FFFIL file;
            UINT done = 0;
            for (u32 b = 0; b < size; ++b) model[i][at + b] = (u8)rand();
            check(ff_open(&file, fs, path, FA_READ | FA_WRITE | FA_OPEN_ALWAYS) == FR_OK, "açma");
            check(ff_lseek(&file, at) == FR_OK && ff_write(&file, model[i] + at, size, &done) == FR_OK && done == size, "yazma");
            ff_close(&file);
            if (at + size > sizes[i]) sizes[i] = at + size;
        }
        if (round % 60 == 0) compare(fs, "yazarken okunan");
    }
    compare(fs, "yazdıktan sonra okunan");
    DWORD before = 0, after = 0;
    ff_getfree(fs, &before);
    free(lun->read_cache); // diskteki gerçek hâl, önbelleksiz
    lun->read_cache = NULL;
    fs = mount(lun, true);
    compare(fs, "yeniden bağlayınca okunan");
    ff_getfree(fs, &after);
    check(before == after, "boş alan");
    FFFIL file;
    check(ff_open(&file, fs, "/yeni", FA_WRITE | FA_CREATE_ALWAYS) == FR_WRITE_PROTECTED, "salt okunur diske yazılmaz");

    commands = 0;
    walk(fs, "");
    walk(fs, "");
    check(commands < 10, "önbellekteki klasörler diske sorulmaz");
}

int main(int argc, char **argv) {
    image = argc > 1 ? open(argv[1], O_RDWR) : -1;
    struct stat st;
    if (image < 0 || fstat(image, &st)) return 2;
    static UsbHsFsDriveLogicalUnitContext lun;
    lun.block_length = 512;
    lun.block_count = (u64)st.st_size / 512;
    if (argc > 3) {
        measure(&lun, atoi(argv[3]));
    } else {
        correctness(&lun);
        printf("usb sürücüsü: %d kontrol, %d hata\n", checks, failures);
    }
    return failures != 0;
}
