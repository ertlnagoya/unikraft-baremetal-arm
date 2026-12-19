// vzboot.swift — boot a kernel in Linux arm64 Image format with Apple's Virtualization.framework (M1)
//
//   vzboot <kernel> [--initrd <file>] [--cmdline "<args>"] [--mem <MiB>] [--cpus <n>] [--timeout <s>]
//          [--net [--mac <xx:xx:xx:xx:xx:xx>]]
//
// Connects the serial port (virtio-console) to stdin/stdout. No disk is attached. With --net,
// connects one virtio-net (modern virtio-pci) to macOS NAT (VZNATNetworkDeviceAttachment,
// which answers DHCP on 192.168.64.0/24). Without --mac, VZ picks one at random.
// Exits when the guest stops (PSCI SYSTEM_OFF or RESET) or after --timeout seconds.
// Running it requires the com.apple.security.virtualization entitlement (build.sh ad-hoc signs it)
import Foundation
import Virtualization

var kernel: String?
var initrd: String?
var cmdline = ""
var memMiB: UInt64 = 1024
var cpus = 1
var timeout: Double = 0
var net = false
var mac: String?
var args = CommandLine.arguments.dropFirst().makeIterator()
while let a = args.next() {
    switch a {
    case "--initrd": initrd = args.next()
    case "--cmdline": cmdline = args.next() ?? ""
    case "--mem": memMiB = UInt64(args.next() ?? "1024") ?? 1024
    case "--cpus": cpus = Int(args.next() ?? "1") ?? 1
    case "--timeout": timeout = Double(args.next() ?? "0") ?? 0
    case "--net": net = true
    case "--mac": mac = args.next()
    default: kernel = a
    }
}
guard let kernel else {
    FileHandle.standardError.write("usage: vzboot <kernel> [--initrd f] [--cmdline s] [--mem MiB] [--cpus n] [--timeout s] [--net [--mac m]]\n".data(using: .utf8)!)
    exit(2)
}

let boot = VZLinuxBootLoader(kernelURL: URL(fileURLWithPath: kernel))
boot.commandLine = cmdline
if let initrd { boot.initialRamdiskURL = URL(fileURLWithPath: initrd) }

let config = VZVirtualMachineConfiguration()
config.bootLoader = boot
config.platform = VZGenericPlatformConfiguration()
config.cpuCount = cpus
config.memorySize = memMiB * 1024 * 1024

let serial = VZVirtioConsoleDeviceSerialPortConfiguration()
serial.attachment = VZFileHandleSerialPortAttachment(
    fileHandleForReading: FileHandle.standardInput,
    fileHandleForWriting: FileHandle.standardOutput)
config.serialPorts = [serial]

if net {
    let nic = VZVirtioNetworkDeviceConfiguration()
    nic.attachment = VZNATNetworkDeviceAttachment()
    if let mac {
        guard let m = VZMACAddress(string: mac) else {
            FileHandle.standardError.write("bad --mac \(mac)\n".data(using: .utf8)!)
            exit(2)
        }
        nic.macAddress = m
    }
    FileHandle.standardError.write("[vzboot] net: NAT, mac \(nic.macAddress.string)\n".data(using: .utf8)!)
    config.networkDevices = [nic]
}

do { try config.validate() } catch {
    FileHandle.standardError.write("invalid configuration: \(error)\n".data(using: .utf8)!)
    exit(1)
}

final class Delegate: NSObject, VZVirtualMachineDelegate {
    func guestDidStop(_ vm: VZVirtualMachine) {
        FileHandle.standardError.write("[vzboot] guest stopped\n".data(using: .utf8)!)
        exit(0)
    }
    func virtualMachine(_ vm: VZVirtualMachine, didStopWithError error: Error) {
        FileHandle.standardError.write("[vzboot] stopped with error: \(error)\n".data(using: .utf8)!)
        exit(1)
    }
}
let delegate = Delegate()
let vm = VZVirtualMachine(configuration: config)
vm.delegate = delegate
vm.start { result in
    if case .failure(let error) = result {
        FileHandle.standardError.write("[vzboot] start failed: \(error)\n".data(using: .utf8)!)
        exit(1)
    }
    FileHandle.standardError.write("[vzboot] started\n".data(using: .utf8)!)
}
if timeout > 0 {
    DispatchQueue.main.asyncAfter(deadline: .now() + timeout) {
        FileHandle.standardError.write("[vzboot] timeout\n".data(using: .utf8)!)
        exit(3)
    }
}
RunLoop.main.run()
