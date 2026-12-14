# Refuses to flash when the connected MCU is not the board selected in the IDE.
#
# platform.txt sources this file and calls wch_check_chip_id after "halt" and
# before "program", so a mismatch stops the upload before anything is erased.
# The arguments come from boards.txt:
#   upload.chip_id_addr  address of the 32-bit chip ID register for the series
#   upload.chip_id_mask  bits that identify the part (the rest is the revision)
#   upload.chip_ids      every chip ID the selected board accepts

proc wch_read_chip_id {addr} {
    # The WCH OpenOCD build only has mem2array; newer upstream builds only have read_memory.
    if {[llength [info commands read_memory]]} {
        return [lindex [read_memory $addr 32 1] 0]
    }
    mem2array id 32 $addr 1
    return $id(0)
}

proc wch_check_chip_id {addr mask expected_ids} {
    if {[llength $expected_ids] == 0} {
        echo "** Upload stopped: this board does not list its chip IDs (upload.chip_ids in boards.txt). **"
        resume
        error "no expected chip ID"
    }

    set actual [wch_read_chip_id $addr]
    foreach expected $expected_ids {
        # Tolerate C-style suffixes such as 0x00630600U.
        set expected [string trimright $expected uUlL]
        if {($actual & $mask) == ($expected & $mask)} {
            echo [format "** Chip ID 0x%08X matches the selected board **" $actual]
            return
        }
    }

    echo [format "** Upload stopped: connected MCU has chip ID 0x%08X, but the selected board expects %s. **" $actual [join $expected_ids ", "]]
    echo "** Select the board that matches the connected MCU, or connect the board you meant to program. **"
    # Leave the wrong board running its current firmware rather than halted.
    resume
    error "chip ID mismatch"
}

# OpenOCD prints the result of a sourced file's last command; end on an empty one.
set _wch_check_chip_id_loaded {}
