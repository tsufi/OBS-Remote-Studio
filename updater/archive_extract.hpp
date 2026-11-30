// SPDX-License-Identifier: GPL-2.0-or-later
// Included inside main.cpp's anonymous namespace, after SHA-256 helpers.
#ifdef ORS_HAVE_LIBARCHIVE
void extractPackage(const fs::path &archivePath, const std::string &expected, const fs::path &directory, bool includeHelper=false) {
    ordinaryPath(archivePath);
    require(fs::is_regular_file(archivePath), "Expected a regular ZIP file");
    require(directory.is_absolute() && directory == directory.lexically_normal(), "Use normalized absolute staging path");
    ordinaryPath(directory.parent_path());
    const auto length=fs::file_size(archivePath);
    require(length>0 && length<=maxBytes,"ZIP size outside permitted range");
    // Hash and parse the exact same bounded byte buffer, not a second file read.
    std::vector<char> bytes(static_cast<std::size_t>(length));
    std::ifstream input(archivePath,std::ios::binary);
    require(bool(input.read(bytes.data(),static_cast<std::streamsize>(bytes.size()))) && input.peek()==std::char_traits<char>::eof() && !input.bad(),"ZIP read failed or size changed");
    Sha256 zipHash; zipHash.add(bytes.data(),bytes.size());
    require(hex(zipHash.finish())==expected,"ZIP SHA-256 mismatch");
    std::unique_ptr<struct archive,decltype(&archive_read_free)> reader(archive_read_new(),archive_read_free);
    require(bool(reader),"Cannot allocate ZIP reader");
    require(archive_read_support_format_zip_seekable(reader.get())==ARCHIVE_OK,"Cannot enable ZIP format");
    require(archive_read_open_memory(reader.get(),bytes.data(),bytes.size())==ARCHIVE_OK,"Invalid ZIP archive");
#ifdef _WIN32
    const std::string wanted="obs-remote-studio/obs-remote-studio.dll";
    const std::string helperMember="updater/obs-remote-studio-updater.exe";
    const fs::path helperName=L"obs-remote-studio-updater.exe";
#else
    const std::string wanted="bin/64bit/obs-remote-studio.so";
    const std::string helperMember="updater/obs-remote-studio-updater";
    const fs::path helperName="obs-remote-studio-updater";
#endif
    std::set<std::string> seen;
    std::vector<char> candidate, helperCandidate;
    std::uintmax_t total=0;
    struct archive_entry *entry=nullptr;
    int result=ARCHIVE_OK;
    unsigned count=0;
    while((result=archive_read_next_header(reader.get(),&entry))==ARCHIVE_OK) {
        require(++count<=128,"Too many ZIP members");
        const char *raw=archive_entry_pathname(entry);
        require(raw!=nullptr,"ZIP member has no name");
        std::string name(raw);
        std::replace(name.begin(),name.end(),'\\','/');
        require(!name.empty() && name.front()!='/' && name.find(':')==std::string::npos,"Unsafe ZIP path");
        if(name.compare(0,2,"./")==0)name.erase(0,2);
        const auto type=archive_entry_filetype(entry);
        require((type==AE_IFREG || type==AE_IFDIR) && !archive_entry_symlink(entry) && !archive_entry_hardlink(entry),"ZIP contains a link or unsupported file type");
        require(archive_entry_is_encrypted(entry)==0,"Encrypted ZIP member refused");
        if(type==AE_IFDIR && !name.empty() && name.back()=='/')name.pop_back();
        if(name.empty() || name==".") {
            require(type==AE_IFDIR,"Invalid root ZIP member");
            require(archive_read_data_skip(reader.get())==ARCHIVE_OK,"ZIP directory read failed");
            continue;
        }
        require(name.size()<=512 && name.front()!='/' && name.find(':')==std::string::npos,"Unsafe ZIP path");
        // Never use an archive member pathname as an output filesystem path.
        for(std::size_t start=0;;) {
            auto end=name.find('/',start); auto part=name.substr(start,end-start);
            require(!part.empty() && part!="." && part!="..","Unsafe ZIP path component");
            if(end==std::string::npos)break;
            start=end+1;
        }
        std::string key=name;
        for(char &c:key)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
        require(seen.insert(key).second,"Duplicate ZIP member");
        const auto size=archive_entry_size(entry);
        require(archive_entry_size_is_set(entry) && size>=0 && static_cast<std::uintmax_t>(size)<=maxBytes,"Invalid or oversized ZIP member");
        total+=static_cast<std::uintmax_t>(size);
        require(total<=2*maxBytes,"ZIP expansion limit exceeded");
        if(name!=wanted && !(includeHelper && name==helperMember)) {
            require(archive_read_data_skip(reader.get())==ARCHIVE_OK,"ZIP member skip failed");
            continue;
        }
        require(type==AE_IFREG && size>0,"Invalid required ZIP member");
        auto &payload=name==wanted?candidate:helperCandidate;
        payload.resize(static_cast<std::size_t>(size));
        std::size_t offset=0;
        while(offset<payload.size()) {
            auto got=archive_read_data(reader.get(),payload.data()+offset,payload.size()-offset);
            require(got>0,"Plugin ZIP member truncated or corrupt");
            offset+=static_cast<std::size_t>(got);
        }
        char extra=0;
        require(archive_read_data(reader.get(),&extra,1)==0,"Plugin ZIP member size or CRC mismatch");
    }
    require(result==ARCHIVE_EOF && !candidate.empty(),"Invalid ZIP or missing platform plugin binary");
    require(!includeHelper || !helperCandidate.empty(),"Missing platform updater helper in ZIP");
    require(archive_read_close(reader.get())==ARCHIVE_OK,"ZIP close failed");
    require(fs::create_directory(directory),"Staging directory must not already exist");
    const auto output=directory/binaryName;
    const auto helperOutput=directory/helperName;
    // Both names are fixed by the platform; archive paths are never used as output paths.
    auto writeVerified=[&](const fs::path &path,const std::vector<char> &payload) {
        Sha256 hash; hash.add(payload.data(),payload.size());
        const auto digest=hex(hash.finish());
        std::ofstream out(path,std::ios::binary|std::ios::trunc);
        require(bool(out.write(payload.data(),static_cast<std::streamsize>(payload.size()))),"Candidate write failed");
        out.close(); require(bool(out),"Candidate close failed");
#ifndef _WIN32
        fs::permissions(path,fs::perms::owner_read|fs::perms::owner_write,fs::perm_options::replace);
#endif
        require(fileHash(path)==digest,"Extracted binary verification failed");
        return digest;
    };
    std::string digest, helperDigest;
    try {
#ifndef _WIN32
        fs::permissions(directory,fs::perms::owner_all,fs::perm_options::replace);
#endif
        digest=writeVerified(output,candidate);
        if(includeHelper)helperDigest=writeVerified(helperOutput,helperCandidate);
    } catch(...) {
        std::error_code ec; fs::remove(output,ec); if(includeHelper)fs::remove(helperOutput,ec); fs::remove(directory,ec); throw;
    }
    std::cout << "CANDIDATE_SHA256=" << digest << '\n';
    if(includeHelper)std::cout << "HELPER_SHA256=" << helperDigest << '\n';
}
#endif
