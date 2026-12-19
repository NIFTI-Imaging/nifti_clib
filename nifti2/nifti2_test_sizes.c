/* 2026.12.19  Test large image sizes with headers alone so the tests
 * can run on machines with less memory than the images describe. */
#include "nifti2_io.h"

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

   /* 2026.12.19  Unused dimensions can contain stale values.  They
    * must not change the size of the three-dimensional image. */
   nim->dim[4] = INT64_MAX;
   CHECK(nifti_update_dims_from_array(nim) == 0);
   CHECK(nim->nvox == nvox && nim->nt == 1);

   /* 2026.12.19  A failed update must leave the previous counts intact. */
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

   /* 2026.12.19  Check both kinds of overflow.  With one row the
    * voxels fit but the bytes do not.  Two rows overflow both counts. */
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
   nifti_2_header *hdr;
   nifti_image *nim;
   FILE *fp;

   /* 2026.12.19  Two 1 GiB extensions overflow a signed 32-bit sum.
    * Computing the voxel offset only needs their sizes. */
   image.nifti_type = NIFTI_FTYPE_NIFTI2_1;
   image.ext_list = list;
   image.num_ext = 2;
   list[0].esize = list[1].esize = 1 << 30;
   nifti_set_iname_offset(&image, 2);
   CHECK(image.iname_offset == 544 + total);

   /* 2026.12.19  A header-only read lets us check the first record
    * in a large extension area without writing the entire 2 GiB. */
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

   /* 2026.12.19  Write the opposite byte order so both partial read
    * paths have to swap the selected values. */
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

   /* 2026.12.19  The same brick may occur twice in a selection.
    * Reject a list whose combined byte count would overflow. */
   nim->iname_offset = 544;
   nim->nx = nim->dim[1] = INT64_MAX / 12;
   nim->nvox = nim->nx * nim->ny * nim->nz;
   CHECK(nifti_nim_has_valid_dims(nim, 0));
   CHECK(nifti_image_load_bricks(nim, 2, bricks, &list) < 0);
   CHECK(list.bricks == NULL);

   /* 2026.12.19  A size error must be caught before the original
    * file is opened for writing and its contents are lost. */
   nim->nx = nim->dim[1] = INT64_MAX;
   nim->data = buffer;
   CHECK(nifti_image_write_status(nim) != 0);
   nim->data = NULL;
   CHECK(nifti_get_filesize(fname) == 544 + sizeof(voxels));
   nifti_image_free(nim);
   return 0;
}

int main(void)
{
   const char *fname = "nifti2_test_sizes.nii";
   int rv;

   if( test_image_sizes() ) return 1;
   rv = test_extension_sizes(fname);
   if( !rv ) rv = test_partial_reads(fname);
   remove(fname);
   return rv;
}
