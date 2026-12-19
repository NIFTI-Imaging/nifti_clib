/* Build a private copy to inject I/O failures and test size limits
 * without exporting helpers or allocating large buffers. */
#include "znzlib.h"

#define CHECK(test) do {                                                  \
   if( !(test) ){                                                         \
      fprintf(stderr, "** %s:%d: failed %s\n", __FILE__, __LINE__, #test); \
      return 1;                                                           \
   }                                                                      \
} while(0)

static int short_write, fail_seek, wrong_pos, fail_close, fail_alloc;
static int writes, closes;

static size_t test_write(const void *buf, size_t size, size_t n, znzFile fp)
{
   if( ++writes == short_write && n ) n--;
   return znzwrite(buf, size, n, fp);
}

static znz_off_t test_seek(znzFile fp, znz_off_t offset, int whence)
{
   if( fail_seek ) return fp->withz ? -1 : 1;  /* positive fseek error */
   return znzseek(fp, offset, whence);
}

static znz_off_t test_tell(znzFile fp)
{
   return znztell(fp) - (wrong_pos && --wrong_pos == 0);
}

static int test_close(znzFile *fp)
{
   int rv = Xznzclose(fp);
   return ++closes == fail_close ? -1 : rv;
}

static void *test_realloc(void *ptr, size_t size)
{
   if( fail_alloc && --fail_alloc == 0 ) return NULL;
   return realloc(ptr, size);
}

#define znzwrite test_write
#define znzseek test_seek
#define znztell test_tell
#define Xznzclose test_close
#define realloc test_realloc
#include "nifti2_io.c"
#undef realloc
#undef Xznzclose
#undef znztell
#undef znzseek
#undef znzwrite

/* Test the extension size limit without allocating the payload. */
static int test_limits(void)
{
   nifti_image nim = { 0 }, dest = { 0 };
   nifti_image *copy;
   nifti1_extension *saved;
   int code = NIFTI_ECODE_COMMENT;
   int64_t count = (int64_t)INT_MAX + 1;

   CHECK(nifti_aligned_esize(0) == 16);
   CHECK(nifti_aligned_esize(2147483624) == 2147483632);
   CHECK(nifti_aligned_esize(2147483625) < 0);
   CHECK(!nifti_valid_ext_count(-1) && !nifti_valid_ext_count(count));
   CHECK(nifti_valid_ext_count(INT_MAX) ==
         (INT_MAX <= SIZE_MAX / sizeof(nifti1_extension)));
   CHECK(!nifti_valid_ext_count(SIZE_MAX / sizeof(nifti1_extension) + 1));
   CHECK(!nifti_valid_offset(-1, 0));
   nim.byteorder = 3 - nifti_short_order();
   nim.datatype = DT_COMPLEX128;
   nim.swapsize = 8;
   CHECK(nifti_swap_count(&nim, 8*count) == count);

   CHECK(nifti_add_extension(&nim, "abc", 3, code) == 0);
   saved = nim.ext_list;
   CHECK(nifti_add_extension(&nim, NULL, 3, code) < 0);
   CHECK(nifti_add_extension(&nim, "x", -1, code) < 0);
   CHECK(nifti_add_extension(&nim, "x", INT_MAX, code) < 0);
   nim.num_ext = INT_MAX;
   CHECK(nifti_add_extension(&nim, "x", 1, code) < 0);
   nim.num_ext = 1;
   fail_alloc = 1;
   CHECK(nifti_add_extension(&nim, "x", 1, code) < 0);
   CHECK(nim.num_ext == 1 && nim.ext_list == saved);
   CHECK(memcmp(saved->edata, "abc", 3) == 0);
   CHECK(nifti_add_extension(&nim, "x", 1, code) == 0);
   nim.ext_list[1].esize = INT_MAX;
   CHECK(nifti_copy_extensions(&dest, &nim) < 0);
   CHECK(!dest.ext_list && !dest.num_ext);
   copy = nifti_copy_nim_info(&nim);
   CHECK(copy && !copy->num_ext && !copy->ext_list && !copy->data);
   CHECK(copy->datatype == nim.datatype);
   nifti_image_free(copy);
   CHECK(nim.ext_list[0].edata[0] == 'a');
   nim.ext_list[1].esize = 16;
   CHECK(nifti_copy_extensions(&dest, &nim) == 0);
   CHECK(dest.num_ext == 2 && dest.ext_list[1].edata != nim.ext_list[1].edata);
   nifti_free_extensions(&dest);
   nifti_free_extensions(&nim);
   return 0;
}

/* Losing the second extension must leave the voxels intact. */
static int test_extension_alloc_failure(nifti_image *nim)
{
   nifti_image *copy;

   fail_alloc = 2;
   copy = nifti_image_read(nim->fname, 1);
   CHECK(copy && !fail_alloc && !copy->num_ext && !copy->ext_list);
   CHECK(copy->data && nifti_get_volsize(copy) == nifti_get_volsize(nim));
   CHECK(memcmp(copy->data, nim->data, nifti_get_volsize(nim)) == 0);
   nifti_image_free(copy);
   return 0;
}

/* Check that seek and header close failures stop voxel writes. */
static int test_failures(const char *name, int paired)
{
   int64_t dims[8] = { 3, 4, 1, 1 };
   nifti_image *nim = nifti_make_new_nim(dims, DT_UINT8, 1);
   nifti_brick_list list = { 1, 4, NULL };
   znzFile fp;

   CHECK(nim != NULL);
   list.bricks = &nim->data;
   nim->nifti_type = NIFTI_FTYPE_NIFTI2_1;
   CHECK(nifti_set_filenames(nim, name, 0, 1) == 0);
   CHECK(nim->nifti_type == (paired ? NIFTI_FTYPE_NIFTI2_2 : NIFTI_FTYPE_NIFTI2_1));
   remove(nim->iname);

   writes = closes = 0;
   short_write = 1;
   CHECK(nifti_image_write_status(nim) != 0 && writes == 1 && closes == 1);
   short_write = 0;
   writes = closes = 0;
   fail_close = 1;
   CHECK(nifti_image_write_bricks_status(nim, &list) != 0);
   CHECK(closes == 1 && writes == (paired ? 2 : 3));
   if( paired ) CHECK(nifti_get_filesize(nim->iname) < 0);

   writes = closes = 0;
   fail_close = paired + 1;
   CHECK(nifti_image_write_status(nim) != 0 && writes == 3);
   CHECK(closes == paired + 1);
   fail_close = 0;
   writes = closes = 0;
   fail_seek = 1;
   CHECK(nifti_image_write_bricks_status(nim, &list) != 0);
   CHECK(writes == 2 && closes == paired + 1);
   fail_seek = 0;
   writes = closes = 0;
   wrong_pos = 1;
   CHECK(nifti_image_write_status(nim) != 0 && writes == 2);
   wrong_pos = 0;
   writes = closes = 0;
   short_write = 3;
   CHECK(nifti_image_write_bricks_status(nim, &list) != 0 && writes == 3);
   short_write = 0;

   /* Header-only writes must also check close status. */
   closes = 0;
   fail_close = 1;
   fp = NULL;
   CHECK(nifti_image_write_engine(nim, 0, "wb", &fp, NULL) != 0);
   CHECK(!fp && closes == 1);
   fail_close = 0;

   /* The caller closes a returned stream, including a borrowed one. */
   closes = 0;
   fp = nifti_image_write_hdr_img(nim, 2, "wb");
   CHECK(fp && closes == paired && znztell(fp) == nim->iname_offset);
   CHECK(znzclose(fp) == 0);
   fp = znzopen(nim->iname, "wb", nifti_is_gzfile(nim->iname));
   CHECK(fp != NULL);
   fail_seek = 1;
   CHECK(!nifti_image_write_hdr_img2(nim, 3, "wb", fp, &list));
   CHECK(znzclose(fp) == 0);
   /* Without leave_open the writer closes the borrowed file on error. */
   closes = 0;
   fp = znzopen(nim->iname, "wb", nifti_is_gzfile(nim->iname));
   CHECK(fp && !nifti_image_write_hdr_img2(nim, 1, "wb", fp, &list));
   CHECK(closes == paired + 1);
   fail_seek = 0;

   CHECK(nifti_add_extension(nim, "a", 1, NIFTI_ECODE_COMMENT) == 0);
   CHECK(nifti_add_extension(nim, "b", 1, NIFTI_ECODE_COMMENT) == 0);
   CHECK(nifti_image_write_status(nim) == 0);
   {
      int64_t selection = 2;
      nifti_brick_list read_list = { 0 };
      /* View the four bytes as four bricks.  The first two tells are
       * for the initial seek and the saved base position. */
      nim->ndim = nim->dim[0] = 4;
      nim->nx = nim->dim[1] = 1;
      nim->nt = nim->dim[4] = 4;
      wrong_pos = 3;
      CHECK(nifti_image_load_bricks(nim, 1, &selection, &read_list) <= 0);
      CHECK(!wrong_pos && !read_list.bricks);
      nim->ndim = nim->dim[0] = 3;
      nim->nx = nim->dim[1] = 4;
      nim->nt = nim->dim[4] = 1;
   }
   CHECK(test_extension_alloc_failure(nim) == 0);

   if( !paired ){
      int64_t original = nifti_get_filesize(nim->fname);
      /* A stale voxel count must not extend a single-buffer write. */
      nim->nvox++;
      writes = 0;
      CHECK(nifti_image_write_status(nim) != 0 && !writes);
      CHECK(nifti_get_filesize(nim->fname) == original);
      /* The voxel count fits, but adding the header does not. */
      nim->nx = nim->dim[1] = nim->nvox = list.bsize = INT64_MAX - 543;
      writes = 0;
      CHECK(nifti_image_write_status(nim) != 0);
      CHECK(nifti_image_write_bricks_status(nim, &list) != 0);
      CHECK(writes == 0 && nifti_get_filesize(nim->fname) == original);
   }
   remove(nim->fname);
   remove(nim->iname);
   nifti_image_free(nim);
   return 0;
}

int main(void)
{
   nifti_image *nim;
   CHECK(test_limits() == 0);
   CHECK(test_failures("io.nii", 0) == 0);
   CHECK(test_failures("io.nii.gz", 0) == 0);
   CHECK(test_failures("io.hdr", 1) == 0);
   CHECK(test_failures("io.hdr.gz", 1) == 0);

   nim = nifti_make_new_nim(NULL, DT_UINT8, 1);
   CHECK(nim && nifti_set_filenames(nim, "io.nia", 0, 1) == 0);
   closes = 0;
   fail_close = 1;
   CHECK(nifti_image_write_status(nim) != 0 && closes == 1);
   fail_close = 0;
   CHECK(nifti_add_extension(nim, "a", 1, NIFTI_ECODE_COMMENT) == 0);
   CHECK(nifti_add_extension(nim, "b", 1, NIFTI_ECODE_COMMENT) == 0);
   CHECK(nifti_image_write_status(nim) == 0);
   CHECK(test_extension_alloc_failure(nim) == 0);
   remove(nim->fname);
   nifti_image_free(nim);
   return 0;
}
