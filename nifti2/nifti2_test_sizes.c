/* Test large image sizes without allocating the voxel data. */
#include "nifti2_io.h"
#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#else
#include <sys/stat.h>
#endif

#define CHECK(test) do {                                                  \
   if( !(test) ){                                                         \
      fprintf(stderr, "** %s:%d: failed %s\n", __FILE__, __LINE__, #test); \
      return 1;                                                           \
   }                                                                      \
} while(0)

static int test_image_sizes(void)
{
   int64_t dims[8] = { 3, 65536, 32768, 1 };
   int64_t nvox = (int64_t)INT32_MAX + 1;
   nifti_2_header *hdr;
   nifti_image *nim;

   hdr = nifti_make_new_n2_header(dims, DT_INT16);
   CHECK(hdr != NULL);
   CHECK(nifti_hdr2_looks_good(hdr));
   nim = nifti_convert_n2hdr2nim(*hdr, NULL);
   CHECK(nim != NULL);
   CHECK(nim->nvox == nvox);
   CHECK(nifti_get_volsize(nim) == 2 * nvox);

   /* Ignore stale lengths in unused dimensions. */
   nim->dim[4] = INT64_MAX;
   CHECK(nifti_update_dims_from_array(nim) == 0);
   CHECK(nim->nvox == nvox && nim->nt == 1);

   /* A failed update must preserve the previous counts. */
   nim->dim[1] = INT64_MAX;
   CHECK(nifti_update_dims_from_array(nim) != 0);
   CHECK(nim->nx == dims[1] && nim->nvox == nvox);
   nim->nx = INT64_MAX;
   CHECK(!nifti_nim_has_valid_dims(nim, 0));
   nim->nvox = INT64_MAX / 2;
   CHECK(nifti_get_volsize(nim) == INT64_MAX - 1);
   nim->nvox++;
   CHECK(nifti_get_volsize(nim) == -1);
   nifti_image_free(nim);

   /* One row overflows the byte count.  Two also overflow the voxel count. */
   hdr->dim[1] = INT64_MAX;
   hdr->dim[2] = 1;
   CHECK(!nifti_hdr2_looks_good(hdr));
   CHECK(nifti_convert_n2hdr2nim(*hdr, NULL) == NULL);
   hdr->dim[2] = 2;
   CHECK(!nifti_hdr2_looks_good(hdr));
   CHECK(nifti_convert_n2hdr2nim(*hdr, NULL) == NULL);
   dims[1] = INT64_MAX;
   CHECK(nifti_make_new_n2_header(dims, DT_INT16) == NULL);

   hdr->dim[1] = 1;
   hdr->dim[0] = 0;
   CHECK(!nifti_hdr2_looks_good(hdr));
   CHECK(nifti_convert_n2hdr2nim(*hdr, NULL) == NULL);
   hdr->dim[0] = 8;
   CHECK(!nifti_hdr2_looks_good(hdr));
   nifti_swap_as_nifti2(hdr);
   CHECK(nifti_convert_n2hdr2nim(*hdr, NULL) == NULL);
   free(hdr);
   return 0;
}

static int test_extension_sizes(const char *fname)
{
   nifti_image image = { 0 };
   nifti1_extension list[2] = { { 0 } };
   nifti1_extender extender = { { 1, 0, 0, 0 } };
   int32_t record[4] = { 16, NIFTI_ECODE_COMMENT, 0, 0 };
   int64_t total = (int64_t)INT32_MAX + 1;
   nifti_1_header *hdr1;
   nifti_2_header *hdr;
   nifti_image *nim;
   FILE *fp;

   /* Two 1 GiB extensions overflow a signed 32-bit sum. */
   image.nifti_type = NIFTI_FTYPE_NIFTI2_1;
   image.ext_list = list;
   image.num_ext = 2;
   list[0].esize = list[1].esize = 1 << 30;
   nifti_set_iname_offset(&image, 2);
   CHECK(image.iname_offset == 544 + total);

   /* Round up past both extensions and read back the full offset. */
   image.nifti_type = NIFTI_FTYPE_NIFTI1_1;
   nifti_set_iname_offset(&image, 1);
   CHECK(image.iname_offset == total + 512);
   hdr1 = nifti_make_new_n1_header(NULL, DT_UINT8);
   CHECK(hdr1 != NULL);
   hdr1->vox_offset = (float)image.iname_offset;
   nim = nifti_convert_n1hdr2nim(*hdr1, NULL);
   CHECK(nim && nim->iname_offset == image.iname_offset);
   nifti_image_free(nim);
   hdr1->vox_offset = -(float)INT64_MIN;
   CHECK(!nifti_convert_n1hdr2nim(*hdr1, NULL));
   hdr1->vox_offset = NAN;
   CHECK(!nifti_convert_n1hdr2nim(*hdr1, NULL));
   hdr1->magic[1] = 'i';
   nim = nifti_convert_n1hdr2nim(*hdr1, NULL);
   CHECK(nim && nim->iname_offset == 0);
   nifti_image_free(nim);
   hdr1->vox_offset = 32;
   nim = nifti_convert_n1hdr2nim(*hdr1, NULL);
   CHECK(nim && nim->iname_offset == 32);
   nifti_image_free(nim);
   free(hdr1);

   /* Test the first record without writing the full 2 GiB extension area. */
   hdr = nifti_make_new_n2_header(NULL, DT_UINT8);
   CHECK(hdr != NULL);
   hdr->vox_offset = 544 + total;
   fp = fopen(fname, "wb");
   CHECK(fp != NULL);
   CHECK(fwrite(hdr, sizeof(*hdr), 1, fp) == 1);
   CHECK(fwrite(&extender, sizeof(extender), 1, fp) == 1);
   CHECK(fwrite(record, sizeof(record), 1, fp) == 1);
   CHECK(fclose(fp) == 0);
   free(hdr);

   nim = nifti_image_read(fname, 0);
   CHECK(nim != NULL && nim->num_ext == 1);
   CHECK(nim->ext_list[0].esize == 16);
   CHECK(nim->ext_list[0].ecode == NIFTI_ECODE_COMMENT);
   nifti_image_free(nim);
   return 0;
}

/* The first extension is complete, but only the second header is present. */
static int test_short_extension(const char *fname, const char *iname)
{
   nifti_2_header *hdr = nifti_make_new_n2_header(NULL, DT_UINT8);
   nifti1_extender extender = { { 1, 0, 0, 0 } };
   int32_t record[4] = { 16, NIFTI_ECODE_COMMENT, 0, 0 };
   nifti_brick_list list = { 0 };
   nifti_image *nim;
   znzFile fp;

   CHECK(hdr != NULL);
   if( iname ){
      hdr->magic[1] = 'i';
      fp = znzopen(iname, "wb", 1);
      CHECK(fp && znzwrite("x", 1, 1, fp) == 1);
      CHECK(znzclose(fp) == 0);
   } else
      hdr->vox_offset = sizeof(*hdr) + sizeof(extender) + 2*sizeof(record);

   fp = znzopen(fname, "wb", nifti_is_gzfile(fname));
   CHECK(fp && znzwrite(hdr, sizeof(*hdr), 1, fp) == 1);
   CHECK(znzwrite(&extender, sizeof(extender), 1, fp) == 1);
   CHECK(znzwrite(record, sizeof(record), 1, fp) == 1);
   CHECK(znzwrite(record, 8, 1, fp) == 1);
   CHECK(znzclose(fp) == 0);
   free(hdr);

   nim = nifti_image_read(fname, 0);
   CHECK(nim && !nim->num_ext && !nim->ext_list && !nim->data);
   nifti_image_free(nim);
   if( iname ){
      nim = nifti_image_read_bricks(fname, 0, NULL, &list);
      CHECK(nim && !nim->num_ext && !nim->ext_list);
      CHECK(list.nbricks == 1 && *(char *)list.bricks[0] == 'x');
      nifti_free_NBL(&list);
      nifti_image_free(nim);
      remove(iname);
   } else
      CHECK(!nifti_image_read(fname, 1));  /* missing voxel */
   remove(fname);
   return 0;
}

static int test_repeated_brick(const char *fname)
{
   int64_t dims[8] = { 3, 2, 3, 4 }, indices[2] = { 0, 0 };
   nifti_brick_list list = { 0 };
   nifti_image *nim = nifti_make_new_nim(dims, DT_UINT8, 1);

   CHECK(nim && nifti_set_filenames(nim, fname, 0, 1) == 0);
   nim->dt = nim->pixdim[4] = 0;
   nim->dim[1] = 1;  /* stale array, nx still describes the buffer */
   memset(nim->data, 42, 24);
   CHECK(nifti_image_write_status(nim) == 0);
   CHECK(nim->dim[1] == 1);
   nifti_image_free(nim);

   nim = nifti_image_read_bricks(fname, 2, indices, &list);
   CHECK(nim && nim->ndim == 4 && nim->nt == 2 && nim->nvox == 48);
   CHECK(nim->dt == 1 && nim->pixdim[4] == 1);
   CHECK(list.nbricks == 2 && list.bsize == 24);
   CHECK(memcmp(list.bricks[0], list.bricks[1], 24) == 0);
   nifti_free_NBL(&list);
   nifti_image_free(nim);
   return 0;
}

static int test_partial_reads(const char *fname)
{
   int64_t dims[8] = { 3, 3, 2, 2 };
   int64_t collapse[8] = { 0, -1, 1, -1 };
   int64_t start[3] = { 1, 0, 0 }, size[3] = { 2, 2, 1 };
   int16_t voxels[12] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
   int16_t rows[6] = { 4, 5, 6, 10, 11, 12 };
   int16_t region[4] = { 2, 3, 5, 6 };
   int16_t buffer[6];
   void *data = buffer;
   int64_t bricks[2] = { 0, 0 };
   nifti_brick_list list = { 0 };
   nifti_2_header *hdr;
   nifti_image *nim;
   int32_t extender = 0;
   FILE *fp;

   /* Force both partial read paths to swap the selected values. */
   hdr = nifti_make_new_n2_header(dims, DT_INT16);
   CHECK(hdr != NULL);
   hdr->vox_offset = sizeof(*hdr) + sizeof(extender);
   nifti_swap_as_nifti2(hdr);
   nifti_swap_2bytes(12, voxels);
   fp = fopen(fname, "wb");
   CHECK(fp != NULL);
   CHECK(fwrite(hdr, sizeof(*hdr), 1, fp) == 1);
   CHECK(fwrite(&extender, sizeof(extender), 1, fp) == 1);
   CHECK(fwrite(voxels, sizeof(voxels), 1, fp) == 1);
   CHECK(fclose(fp) == 0);
   free(hdr);

   nim = nifti_image_read(fname, 0);
   CHECK(nim != NULL);
   /* A three-byte voxel cannot hold whole two-byte swap units. */
   nim->nbyper = 3;
   CHECK(nifti_read_collapsed_image(nim, collapse, &data) < 0);
   nim->nbyper = 2;
   CHECK(nifti_read_collapsed_image(nim, collapse, &data) == sizeof(rows));
   CHECK(data == buffer && memcmp(data, rows, sizeof(rows)) == 0);
   data = NULL;
   CHECK(nifti_read_subregion_image(nim, start, size, &data) == sizeof(region));
   CHECK(memcmp(data, region, sizeof(region)) == 0);
   free(data);

   data = buffer;
   size[0] = 0;
   CHECK(nifti_read_subregion_image(nim, start, size, &data) < 0);
   size[0] = 2;
   start[0] = INT64_MAX;
   CHECK(nifti_read_subregion_image(nim, start, size, &data) < 0);
   start[0] = -1;
   size[0] = 1;
   CHECK(nifti_read_subregion_image(nim, start, size, &data) < 0);
   collapse[2] = -2;
   CHECK(nifti_read_collapsed_image(nim, collapse, &data) < 0);
   collapse[2] = 1;
   nim->iname_offset = INT64_MAX;
   CHECK(nifti_read_collapsed_image(nim, collapse, &data) < 0);
   CHECK(data == buffer);

   /* Repeating a brick can overflow the selection size. */
   nim->iname_offset = 544;
   nim->nx = nim->dim[1] = INT64_MAX / 12;
   nim->nvox = nim->nx * nim->ny * nim->nz;
   CHECK(nifti_nim_has_valid_dims(nim, 0));
   CHECK(nifti_image_load_bricks(nim, 2, bricks, &list) < 0);
   CHECK(list.bricks == NULL);

   /* A size error must leave the original file intact. */
   nim->nx = nim->dim[1] = INT64_MAX;
   nim->data = buffer;
   CHECK(nifti_image_write_status(nim) != 0);
   nim->data = NULL;
   CHECK(nifti_get_filesize(fname) == 544 + sizeof(voxels));
   nifti_image_free(nim);
   return 0;
}

/* Check zero padding and voxel placement across an alignment boundary. */
static int test_round_trip(const char *name, int type)
{
   int64_t dims[8] = { 3, 2, 1, 1 };
   int16_t values[] = { 123, -456 };
   void *brick = values;
   nifti_brick_list list = { 1, sizeof(values), &brick };
   nifti_image *nim = nifti_make_new_nim(dims, DT_INT16, 0), *copy;
   int len, i;

   CHECK(nim != NULL);
   nim->nifti_type = type;
   CHECK(nifti_set_filenames(nim, name, 0, 1) == 0);
   for( len = 7; len <= 9; len++ )
      CHECK(nifti_add_extension(nim,"123456789",len,NIFTI_ECODE_COMMENT) == 0);
   CHECK(nifti_image_write_bricks_status(nim, &list) == 0);
   copy = nifti_image_read(nim->fname, 1);
   CHECK(copy && copy->num_ext == 3 && copy->nifti_type == type);
   CHECK(memcmp(copy->data, values, sizeof(values)) == 0);
   for( len = 7; len <= 9; len++ ){
      nifti1_extension *ext = &copy->ext_list[len-7];
      CHECK(ext->esize == (len <= 8 ? 16 : 32));
      CHECK(memcmp(ext->edata, "123456789", len) == 0);
      for( i = len; i < ext->esize - 8; i++ ) CHECK(ext->edata[i] == 0);
   }
   nifti_image_free(copy);

   /* Omit a malformed list before placing voxels.  Leave the caller's
    * extensions intact so they can still be corrected or freed. */
   nim->ext_list[1].esize = 15;
   CHECK(nifti_image_write_bricks_status(nim, &list) == 0);
   CHECK(nim->num_ext == 3 && nim->ext_list[1].esize == 15);
   copy = nifti_image_read(nim->fname, 1);
   CHECK(copy && !copy->num_ext && !copy->ext_list);
   CHECK(memcmp(copy->data, values, sizeof(values)) == 0);
   if( type == NIFTI_FTYPE_NIFTI1_1 ) CHECK(copy->iname_offset == 352);
   if( type == NIFTI_FTYPE_NIFTI2_1 ) CHECK(copy->iname_offset == 544);
   nifti_image_free(copy);
   remove(nim->fname);
   remove(nim->iname);
   nifti_image_free(nim);
   return 0;
}

/* Swapping a complex voxel as one unit reverses its components. */
static int test_swaps(const char *fname)
{
   nifti_image nim = { 0 };
   double values[] = { -11.5, 27.25, 8, -6 }, raw[4], result[4];
   float pair[] = { 13.5f, -23.25f }, swapped[2], output[2];
   znzFile fp;

   nim.byteorder = 3 - nifti_short_order();
   memcpy(raw, values, sizeof(raw));
   memcpy(swapped, pair, sizeof(pair));
   nifti_swap_8bytes(4, raw);
   nifti_swap_4bytes(2, swapped);
   fp = znzopen(fname, "wb", 0);
   CHECK(fp && znzwrite(raw, sizeof(raw), 1, fp) == 1);
   CHECK(znzwrite(swapped, sizeof(swapped), 1, fp) == 1);
   CHECK(znzclose(fp) == 0);
   fp = znzopen(fname, "rb", 0);
   CHECK(fp != NULL);
   nim.datatype = DT_FLOAT64;
   nim.swapsize = 0;
   CHECK(nifti_read_buffer(fp, result, 8, &nim) < 0);
   nim.swapsize = 3;
   CHECK(nifti_read_buffer(fp, result, 8, &nim) < 0 && znztell(fp) == 0);
   nim.swapsize = 8;
   CHECK(nifti_read_buffer(fp, result, 16, &nim) == 16);
   nim.datatype = DT_COMPLEX128;
   CHECK(nifti_read_buffer(fp, result+2, 16, &nim) == 16);
   CHECK(memcmp(result, values, sizeof(values)) == 0);
   nim.datatype = DT_COMPLEX64;
   nim.swapsize = 4;
   CHECK(nifti_read_buffer(fp, output, 8, &nim) == 8);
   CHECK(memcmp(output, pair, sizeof(pair)) == 0);
   CHECK(znzseek(fp, sizeof(raw), SEEK_SET) == 0);
   CHECK(nifti_read_buffer(fp, output, 5, &nim) == 5);
   CHECK(output[0] == pair[0] && !memcmp(output+1, swapped+1, 1));
   CHECK(nifti_read_buffer(fp, output, 4, &nim) < 0);
   CHECK(znzclose(fp) == 0);
   return 0;
}

/* Select and repeat one-byte bricks on both sides of 2 and 4 GiB. */
static int test_sparse(const char *fname)
{
   int64_t two = INT64_C(1)<<31, four = two*2;
   int64_t pos[] = { two-1, two+1, four-1, four+1 };
   int64_t dims[8] = { 4, 1, 1, 1, four+2-544 };
   int64_t indices[5], collapse[8] = { 4, -1, -1, -1 };
   int64_t start[4] = { 0 }, size[4] = { 1, 1, 1, 3 };
   int order[] = { 3, 0, 2, 3, 1 }, i;
   unsigned char values[] = { 17, 33, 64, 129 }, buffer[3];
   void *data = buffer;
   nifti_brick_list list = { 0 };
   nifti_2_header *hdr;
   nifti_image *nim;
   znzFile fp;

#ifndef _WIN32
   if( sizeof(znz_off_t) < 8 || sizeof(long) < 8 ){
      /* Reject offsets that would wrap to byte 1. */
      nim = nifti_make_new_nim(NULL, DT_UINT8, 0);
      CHECK(nim && nifti_set_filenames(nim, fname, 0, 1) == 0);
      nim->iname_offset = four+1;
      CHECK(nifti_image_load(nim) < 0);
      nifti_image_free(nim);
      return 0;
   }
#endif
   hdr = nifti_make_new_n2_header(dims, DT_UINT8);
   CHECK(hdr != NULL);
   hdr->vox_offset = 544;
   fp = znzopen(fname, "wb", 0);
   CHECK(fp && znzwrite(hdr, sizeof(*hdr), 1, fp) == 1);
   free(hdr);
#ifdef _WIN32
   {
      /* Request sparse storage to avoid allocating 4 GiB on Windows. */
      DWORD returned;
      HANDLE handle = (HANDLE)_get_osfhandle(_fileno(fp->nzfptr));
      if( !DeviceIoControl(handle, FSCTL_SET_SPARSE, NULL, 0, NULL, 0,
                           &returned, NULL) ){
         fprintf(stderr,"skipping sparse test on unsupported volume\n");
         CHECK(znzclose(fp) == 0);
         return 0;
      }
   }
#else
   {
      /* Probe a small hole on the actual test volume before seeking 4 GiB.
       * st_blocks counts 512-byte units, independent of the block size. */
      struct stat st;
      const int probe = 1024*1024;
      CHECK(znzseek(fp, probe, SEEK_SET) == 0);
      CHECK(nifti_write_buffer(fp, values, 1) == 1);
      CHECK(fflush(fp->nzfptr) == 0);
      if( stat(fname, &st) != 0 || st.st_blocks <= 0 ||
          st.st_blocks >= probe/512/2 ){
         fprintf(stderr,"skipping large offsets, sparse storage unconfirmed\n");
         CHECK(znzclose(fp) == 0);
         return 0;
      }
   }
#endif
   for( i = 0; i < 4; i++ ){
      CHECK(znzseek(fp, pos[i], SEEK_SET) == 0 && znztell(fp) == pos[i]);
      CHECK(nifti_write_buffer(fp, &values[i], 1) == 1);
   }
   CHECK(znzclose(fp) == 0);
   CHECK(nifti_get_filesize(fname) == four+2);
   nim = nifti_image_read(fname, 0);
   CHECK(nim && nim->nt == dims[4]);
   for( i = 0; i < 5; i++ ) indices[i] = pos[order[i]] - 544;
   CHECK(nifti_image_load_bricks(nim, 5, indices, &list) == 5);
   for( i = 0; i < 5; i++ )
      CHECK(*(unsigned char *)list.bricks[i] == values[order[i]]);
   nifti_free_NBL(&list);
   collapse[4] = indices[0];
   CHECK(nifti_read_collapsed_image(nim, collapse, &data) == 1);
   CHECK(buffer[0] == values[3]);
   start[3] = indices[2];
   CHECK(nifti_read_subregion_image(nim, start, size, &data) == 3);
   CHECK(buffer[0] == values[2] && !buffer[1] && buffer[2] == values[3]);
   nim->iname_offset = four+1;
   nim->dim[4] = nim->nt = nim->nvox = 1;
   CHECK(nifti_image_load(nim) == 0 && *(unsigned char *)nim->data == values[3]);
   nifti_image_free(nim);
   return 0;
}

int main(void)
{
   const char *fname = "nifti2_test_sizes.nii";
   int rv;

   if( test_image_sizes() ) return 1;
   rv = test_extension_sizes(fname);
   if( !rv ) rv = test_short_extension(fname, NULL);
   if( !rv ) rv = test_short_extension("short.hdr.gz", "short.img.gz");
   if( !rv ) rv = test_repeated_brick(fname);
   if( !rv ) rv = test_partial_reads(fname);
   if( !rv ) rv = test_swaps(fname);
   if( !rv ) rv = test_sparse(fname);
   remove(fname);
   if( !rv ) rv = test_round_trip("round.nii", NIFTI_FTYPE_NIFTI1_1);
   if( !rv ) rv = test_round_trip("round.hdr", NIFTI_FTYPE_NIFTI2_2);
   if( !rv ) rv = test_round_trip("round.nii.gz", NIFTI_FTYPE_NIFTI2_1);
   if( !rv ) rv = test_round_trip("round.hdr.gz", NIFTI_FTYPE_NIFTI1_2);
   if( !rv ) rv = test_round_trip("round.nia", NIFTI_FTYPE_ASCII);
   return rv;
}
