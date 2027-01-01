"""Connect the pinned SDK's list callbacks to the same slots the UI displays."""
from pathlib import Path


def install_storage(path):
    shared = Path(__file__).resolve().parents[1] / 'shared'
    path.with_name('RecordingIO.h').write_bytes((shared/'RecordingIO.h').read_bytes())
    s=path.read_text()
    if 'SevenExecuteRecording(' in s:
        return

    # Detect late metadata write/flush failures as well as short data writes.
    start=s.index('static void write_param_sfo(')
    end=s.index('\n}',start)
    sfo=s[start:end].replace('static void','static int',1).replace('return;','return 0;')
    sfo=sfo.replace('    fclose(fp);','    int ok=!ferror(fp);\n    return fclose(fp)==0 && ok;')
    assert 'return fclose(fp)==0 && ok;' in sfo
    s=s[:start]+sfo+s[end:]

    # A ListSet has more fields than a StatSet. Its fixed list contains the
    # compatible slots returned by the title, in guest memory, at stride 48.
    start=s.index('static s32 dispatch_func_select(')
    end=s.index('\n}',start)
    fn=s[start:end].replace('scratch_alloc(SAVEDATA_STATSET_SIZE)','scratch_alloc(24)')
    assert 'scratch_alloc(24)' in fn
    fn=fn.replace('    uint32_t pick = 0;', '''    if (!is_save) {
        int requested=SevenReplaySlot();
        if (requested>=0) {
            if (result<0 || requested>99 || !fixed || fixed_n>100)
                return CELL_SAVEDATA_CBRESULT_ERR_FAILURE;
            char slot[32];
            snprintf(slot,sizeof(slot),"BLJS10001REPLAY%02u",(unsigned)requested);
            for (uint32_t i=0; i<fixed_n; ++i) {
                if (!strncmp((const char*)vm_base+fixed+i*48,slot,sizeof(slot))) {
                    snprintf(selected,64,"%s",slot);
                    return result;
                }
            }
            /* A missing selection must never fall through to directory zero. */
            return CELL_SAVEDATA_CBRESULT_ERR_FAILURE;
        }
    }
    uint32_t pick = 0;''')
    s=s[:start]+'#include "RecordingIO.h"\n'+fn+s[end:]

    # Preserve the real guest directory in StatGet while writing into a
    # private sibling. Only the completed transaction gets a visible name.
    start=s.index('static s32 savedata_execute(')
    end=s.index('\n}',start)+2
    body=s[start:end]
    signature=body[:body.index('\n{')]
    inner=signature.replace('savedata_execute(', 'seven_execute_at(')[:-1]+', const char* staging, int discard)'
    body=body.replace(signature,inner).replace('    char save_path[1024];','    int written=0;\n    char save_path[1024];')
    body=body.replace('    build_save_path(save_path, sizeof(save_path), dirName);',
                      '''    if (staging) snprintf(save_path,sizeof(save_path),"%s",staging);
    else build_save_path(save_path,sizeof(save_path),dirName);''')
    body=body.replace('if (is_save && statSet.setParam)', 'if (is_save && !discard && statSet.setParam)')
    body=body.replace('        write_param_sfo(save_path, &params);','''        if (!write_param_sfo(save_path, &params)) {
            free(fileList);
            return CELL_SAVEDATA_ERROR_ACCESS_ERROR;
        }''')
    assert 'if (!write_param_sfo' in body
    body=body.replace('            s32 exc = process_file_op(save_path, &fileSet);','''            int writing = fileSet.fileOperation==CELL_SAVEDATA_FILEOP_WRITE ||
                          fileSet.fileOperation==CELL_SAVEDATA_FILEOP_WRITE_NOTRUNC;
            if (writing && fileSet.fileBufSize<fileSet.fileSize) {
                free(fileList);
                return CELL_SAVEDATA_ERROR_ACCESS_ERROR;
            }
            s32 exc = discard && writing ? (s32)fileSet.fileSize :
                      discard && fileSet.fileOperation==CELL_SAVEDATA_FILEOP_DELETE ? 0 :
                      process_file_op(save_path, &fileSet);
            if (writing && exc>0 && (u32)exc==fileSet.fileSize && fileSet.fileName &&
                !strcmp(fileSet.fileName,!strcmp(dirName,"BLJS10001GAME") ? "GAME" :
                       !strncmp(dirName,"BLJS10001GHOST",14) ? "GHOST" : "REPLAY")) written=1;''')
    assert body.count('    return CELL_OK;')==1 and 'written=1' in body and 'if (staging)' in body
    body=body.replace('    return CELL_OK;', '''    if (is_save && (staging || !strcmp(dirName,"BLJS10001GAME")) && !written)
        return CELL_SAVEDATA_ERROR_ACCESS_ERROR;
    return CELL_OK;''')
    s=s[:start]+body+'''

typedef struct {
    CellSaveDataSetBuf* buf;
    CellSaveDataStatCallback stat;
    CellSaveDataFileCallback file;
    void* userdata;
} SevenSaveRequest;

static int seven_execute_save(void* opaque,const char* slot,const char* staging,int discard) {
    SevenSaveRequest* r=(SevenSaveRequest*)opaque;
    return seven_execute_at(slot,1,r->buf,r->stat,r->file,r->userdata,staging,discard);
}
static unsigned seven_recording_kind(const char* name) {
    if (!name) return 0;
    if (!strncmp(name,"BLJS10001REPLAY",15)) return 1;
    if (!strncmp(name,"BLJS10001GHOST",14)) return 2;
    return 0;
}
'''+signature+'''
{
    SevenSaveRequest request={setBuf,funcStat,funcFile,userdata};
    if (is_save && dirName && !strcmp(dirName,"BLJS10001GAME"))
        return SevenExecuteProfile(&request,seven_execute_save,CELL_SAVEDATA_ERROR_ACCESS_ERROR);
    unsigned kind=is_save ? seven_recording_kind(dirName) : 0;
    if (kind) return SevenExecuteRecording(kind,&request,seven_execute_save,CELL_SAVEDATA_ERROR_ACCESS_ERROR);
    return seven_execute_at(dirName,is_save,setBuf,funcStat,funcFile,userdata,NULL,0);
}'''+s[end:]

    # The standard SDK chooses the first old directory even for a new save.
    # Prefer the title prefix, including when the callback returns no new row.
    start=s.index('s32 cellSaveDataListSave2(')
    end=s.index('\n}',start)
    fn=s[start:end]
    at=fn.index('    if (cbResult.result < 0)')
    fn=fn[:at]+'''    const char* prefix=savedata_host_str((const char*)(uintptr_t)vm_read32((u32)(uintptr_t)setList+8));
    unsigned kind=seven_recording_kind(prefix);
    if (!kind) kind=seven_recording_kind(selectedDir);
    if (cbResult.result<0) SevenRecordingFailed(kind);
    if (kind && cbResult.result>=0) {
        free(dirList);
        return savedata_execute(kind==2 ? "BLJS10001GHOST" : "BLJS10001REPLAY",
                                1,setBuf,funcStat,funcFile,userdata);
    }
'''+fn[at:]
    s=s[:start]+fn+s[end:]
    assert 'int requested=SevenReplaySlot();' in s
    path.write_text(s)
