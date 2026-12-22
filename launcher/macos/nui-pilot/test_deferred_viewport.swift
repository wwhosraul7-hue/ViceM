import Cocoa
import Darwin
import Foundation

let proof=["--pid","21","--window-id","10","--content-insets","24","2","2","2","--pin-size","800","450","--owner-birth","123.45"]
let data=try JSONEncoder().encode(proof)
func read(_ bytes:Data) -> DeferredViewport? {
    var fd: [Int32] = [-1,-1]
    precondition(socketpair(AF_UNIX,SOCK_STREAM,0,&fd)==0)
    precondition(bytes.withUnsafeBytes {Darwin.write(fd[0],$0.baseAddress,$0.count)}==bytes.count)
    _ = Darwin.close(fd[0])
    return readViewport(fd[1])
}
precondition(read(data)?.target.pid==21)
precondition(read(data)?.target.pinSize==CGSize(width:800,height:450))
precondition(read(data)?.ownerBirth==123.45)
precondition(read(Data())==nil)
precondition(read(data+Data("[]".utf8))==nil)
precondition(read(Data(repeating:37,count:513))==nil)
for copy in [Array(proof.dropLast())+["nan"], Array(proof.prefix(9))+Array(proof.suffix(2)),
             Array(proof.dropLast())+["0"], proof+["--interactive"]] {
    precondition(read(try! JSONEncoder().encode(copy))==nil)
}
print("PASS: one-shot private viewport parser requires exact pinned dimensions and native birth, rejects trailing, oversized, malformed and interactive payloads")
